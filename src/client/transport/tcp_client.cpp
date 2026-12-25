#include <stock_exchange/client/transport/tcp_client.hpp>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <limits>
#include <string_view>
#include <string>
#include <utility>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

namespace stock_exchange::client {
namespace {

constexpr std::size_t frame_header_size = 2;
constexpr std::uint16_t maximum_payload_length =
    std::numeric_limits<std::uint16_t>::max();

using SocketHandle = int;
constexpr SocketHandle invalid_socket = -1;
constexpr int not_connected_error = ENOTCONN;
constexpr int timeout_error = ETIMEDOUT;
constexpr int broken_pipe_error = EPIPE;
constexpr int protocol_error = EPROTO;
constexpr int connection_refused_error = ECONNREFUSED;

// Returns the last errno value from the active POSIX socket syscall.
// Callers read it immediately after a failed socket syscall.
int last_socket_error() {
    return errno;
}

// Releases one valid POSIX socket descriptor.
// Ownership callers ensure invalid descriptors never reach this adapter.
void close_socket(SocketHandle socket_handle) {
    close(socket_handle);
}

// Identifies an interrupted syscall that can be retried safely.
bool is_interrupted(int error_code) { return error_code == EINTR; }
// Identifies non-blocking connect states that require readiness waiting.
// A later SO_ERROR query still decides whether the connection succeeded.
bool is_connection_pending(int error_code) {
    return error_code == EINPROGRESS || error_code == EALREADY ||
           error_code == EWOULDBLOCK;
}
// Produces a readable message for a POSIX errno value.
// Keeping this conversion in the transport implementation isolates it from client methods.
std::string socket_error_message(int error_code) {
    return std::strerror(error_code);
}

}  // namespace

// Owns the client’s active socket and closes it when ownership ends.
// Reset is idempotent, so reconnect and destruction cannot double-close a handle.
class TcpClient::SocketOwner {
public:
    // Starts with no descriptor so a client can be safely constructed before connecting.
    // Ownership begins only when a verified candidate is adopted.
    SocketOwner() = default;
    // Closes the active descriptor, if any, through the platform adapter.
    // Destruction therefore remains safe after explicit close calls.
    ~SocketOwner() { reset(); }

    SocketOwner(const SocketOwner&) = delete;
    SocketOwner& operator=(const SocketOwner&) = delete;

    // Reports whether this owner currently contains a usable socket handle.
    // It does not transfer or alter ownership.
    bool valid() const { return handle_ != invalid_socket; }
    // Exposes the borrowed handle for synchronous I/O without transferring ownership.
    // Callers must not close the returned platform handle.
    SocketHandle get() const { return handle_; }
    // Replaces the current handle after a candidate connection has been verified.
    // Any previous handle is closed before adoption.
    void adopt(SocketHandle handle) { reset(handle); }

    // Closes the old handle and installs the replacement, including an invalid handle.
    // Passing no replacement leaves the owner disconnected and reusable.
    void reset(SocketHandle replacement = invalid_socket) {
        if (valid()) {
            close_socket(handle_);
        }
        handle_ = replacement;
    }

private:
    SocketHandle handle_{invalid_socket};
};

namespace {

// Converts a platform error into the stable error value exposed by TcpClient.
// A caller may provide a clearer message for errors such as a graceful disconnect.
TcpError make_error(std::string_view operation, int system_error,
                    std::string message = {}) {
    if (message.empty()) {
        message = socket_error_message(system_error);
    }
    return TcpError{
        .operation = std::string(operation),
        .system_error = system_error,
        .message = std::move(message),
    };
}

// Owns a socket handle and closes it exactly once unless ownership is released.
// Move operations transfer the handle, making failed connection candidates safe.
class OwnedSocket {
public:
    explicit OwnedSocket(SocketHandle handle = invalid_socket) : handle_(handle) {}
    ~OwnedSocket() { reset(); }

    OwnedSocket(const OwnedSocket&) = delete;
    OwnedSocket& operator=(const OwnedSocket&) = delete;

    OwnedSocket(OwnedSocket&& other) noexcept : handle_(other.release()) {}
    OwnedSocket& operator=(OwnedSocket&& other) noexcept {
        if (this != &other) {
            reset(other.release());
        }
        return *this;
    }

    bool valid() const { return handle_ != invalid_socket; }
    SocketHandle get() const { return handle_; }
    SocketHandle release() {
        const SocketHandle released = handle_;
        handle_ = invalid_socket;
        return released;
    }
    void reset(SocketHandle replacement = invalid_socket) {
        if (valid()) {
            close_socket(handle_);
        }
        handle_ = replacement;
    }

private:
    SocketHandle handle_;
};

// Frees an address list on every return path, including failed candidates.
// This keeps getaddrinfo ownership separate from socket ownership.
class AddressList {
public:
    explicit AddressList(addrinfo* addresses = nullptr) : addresses_(addresses) {}
    ~AddressList() {
        if (addresses_ != nullptr) {
            freeaddrinfo(addresses_);
        }
    }

    AddressList(const AddressList&) = delete;
    AddressList& operator=(const AddressList&) = delete;
    AddressList(AddressList&& other) noexcept : addresses_(other.release()) {}
    AddressList& operator=(AddressList&& other) noexcept {
        if (this != &other) {
            if (addresses_ != nullptr) {
                freeaddrinfo(addresses_);
            }
            addresses_ = other.release();
        }
        return *this;
    }

    addrinfo* get() const { return addresses_; }
    addrinfo* release() {
        addrinfo* released = addresses_;
        addresses_ = nullptr;
        return released;
    }

private:
    addrinfo* addresses_;
};

// Waits for a non-blocking socket to become readable or writable.
// EINTR retries with the remaining deadline; zero readiness is a connection timeout.
std::expected<void, TcpError> wait_for_socket(
    SocketHandle socket_handle, bool write_ready,
    std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (true) {
        const auto remaining = deadline - std::chrono::steady_clock::now();
        if (remaining <= std::chrono::steady_clock::duration::zero()) {
            return std::unexpected(
                make_error("connect", timeout_error, "connection timed out"));
        }

        fd_set descriptor_set;
        FD_ZERO(&descriptor_set);
        FD_SET(socket_handle, &descriptor_set);
        const auto remaining_microseconds =
            std::chrono::duration_cast<std::chrono::microseconds>(remaining);
        timeval wait_time{
            .tv_sec = static_cast<long>(remaining_microseconds.count() / 1000000),
            .tv_usec = static_cast<long>(remaining_microseconds.count() % 1000000),
        };

        const int result =
            select(static_cast<int>(socket_handle + 1),
                   write_ready ? nullptr : &descriptor_set,
                   write_ready ? &descriptor_set : nullptr, nullptr,
                   &wait_time);
        if (result > 0) {
            return {};
        }
        if (result == 0) {
            return std::unexpected(
                make_error("connect", timeout_error, "connection timed out"));
        }
        const int error_code = last_socket_error();
        if (!is_interrupted(error_code)) {
            return std::unexpected(make_error("connect", error_code));
        }
    }
}

// Switches a socket between blocking and non-blocking operation.
// Every platform syscall is checked so a candidate cannot proceed half-configured.
std::expected<void, TcpError> set_blocking_mode(SocketHandle socket_handle,
                                                bool blocking,
                                                std::string_view operation) {
    const int flags = fcntl(socket_handle, F_GETFL, 0);
    if (flags == -1) {
        return std::unexpected(make_error(operation, last_socket_error()));
    }
    const int updated_flags = blocking ? (flags & ~O_NONBLOCK)
                                      : (flags | O_NONBLOCK);
    if (fcntl(socket_handle, F_SETFL, updated_flags) == -1) {
        return std::unexpected(make_error(operation, last_socket_error()));
    }
    return {};
}

// Reads or writes exactly the requested byte count despite TCP fragmentation.
// Interrupted calls retry, while zero-byte reads become explicit disconnect errors.
template <typename Transfer>
std::expected<void, TcpError> transfer_exactly(SocketHandle socket_handle,
                                               std::uint8_t* buffer,
                                               std::size_t byte_count,
                                               std::string_view operation,
                                               Transfer transfer) {
    std::size_t transferred_bytes = 0;
    while (transferred_bytes < byte_count) {
        const std::size_t remaining_bytes = byte_count - transferred_bytes;
        const std::size_t syscall_limit =
            std::min<std::size_t>(remaining_bytes,
                                  static_cast<std::size_t>(
                                      std::numeric_limits<int>::max()));
        const int result = transfer(
            socket_handle, buffer + transferred_bytes, syscall_limit);
        if (result > 0) {
            transferred_bytes += static_cast<std::size_t>(result);
            continue;
        }
        if (result == 0 && operation == "receive") {
            return std::unexpected(
                make_error(operation, 0, "peer disconnected gracefully"));
        }
        const int error_code = last_socket_error();
        if (result < 0 && is_interrupted(error_code)) {
            continue;
        }
        return std::unexpected(        make_error(operation, result == 0 ? broken_pipe_error
                                                                  : error_code));
    }
    return {};
}

// Sends a complete frame using repeated bounded send calls.
// TCP may accept only part of a frame, so completion is tracked explicitly.
std::expected<void, TcpError> write_all(SocketHandle socket_handle,
                                        const BinaryFrame& frame) {
    return transfer_exactly(
        socket_handle, const_cast<std::uint8_t*>(frame.data()), frame.size(),
        "send", [](SocketHandle socket, std::uint8_t* data, std::size_t count) {
            return ::send(socket, reinterpret_cast<const char*>(data),
                          static_cast<int>(count), 0);
        });
}

// Receives an exact byte sequence from a connected socket.
// A peer close or partial frame is reported as an error rather than a truncated frame.
std::expected<void, TcpError> read_exactly(SocketHandle socket_handle,
                                           std::uint8_t* buffer,
                                           std::size_t byte_count) {
    return transfer_exactly(
        socket_handle, buffer, byte_count, "receive",
        [](SocketHandle socket, std::uint8_t* data, std::size_t count) {
            return ::recv(socket, reinterpret_cast<char*>(data),
                          static_cast<int>(count), 0);
        });
}

// Reads a complete binary frame after its validated length has been obtained.
// The returned vector retains the original two-byte header for protocol compatibility.
std::expected<BinaryFrame, TcpError> read_frame(SocketHandle socket_handle) {
    std::array<std::uint8_t, frame_header_size> header{};
    if (auto result =
            read_exactly(socket_handle, header.data(), header.size());
        !result.has_value()) {
        return std::unexpected(result.error());
    }
    const std::size_t payload_length =
        (static_cast<std::size_t>(header[0]) << 8) |
        static_cast<std::size_t>(header[1]);
    if (payload_length == 0 || payload_length > maximum_payload_length) {
        return std::unexpected(
            make_error("receive", protocol_error, "invalid frame length"));
    }
    BinaryFrame frame(frame_header_size + payload_length);
    frame[0] = header[0];
    frame[1] = header[1];
    if (auto result = read_exactly(socket_handle, frame.data() + frame_header_size,
                                   payload_length);
        !result.has_value()) {
        return std::unexpected(result.error());
    }
    return frame;
}

// Resolves the configured endpoint and transfers the resulting list to RAII ownership.
// The address list remains valid while each candidate socket is attempted.
std::expected<AddressList, TcpError> resolve_server_addresses(
    const TcpClientConfig& config) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    addrinfo* raw_addresses = nullptr;
    const std::string port = std::to_string(config.port);
    const int result =
        getaddrinfo(config.host.c_str(), port.c_str(), &hints, &raw_addresses);
    if (result != 0) {
        return std::unexpected(
            TcpError{"getaddrinfo", result, gai_strerror(result)});
    }
    return AddressList(raw_addresses);
}

}  // namespace

// Initializes the configured endpoint.
// The owned socket starts invalid and becomes valid only after connect succeeds.
TcpClient::TcpClient(TcpClientConfig client_config)
    : config(std::move(client_config)),
      socket(std::make_unique<SocketOwner>()) {}

// SocketOwner performs the connection cleanup before this destructor returns.
TcpClient::~TcpClient() {
    close();
}

// Resets prior state, resolves candidates, and adopts the first verified connection.
// Non-blocking connect requires write readiness followed by SO_ERROR verification.
std::expected<void, TcpError> TcpClient::connect() {
    close();
    auto addresses = resolve_server_addresses(config);
    if (!addresses.has_value()) {
        return std::unexpected(addresses.error());
    }
    TcpError last_error = make_error("connect", connection_refused_error);
    for (addrinfo* address = addresses->get(); address != nullptr;
         address = address->ai_next) {
        OwnedSocket candidate(
            ::socket(address->ai_family, address->ai_socktype, address->ai_protocol));
        if (!candidate.valid()) {
            last_error = make_error("connect", last_socket_error());
            continue;
        }
        if (auto result =
                set_blocking_mode(candidate.get(), false, "connect");
            !result.has_value()) {
            last_error = result.error();
            continue;
        }
        int connect_result;
        do {
            connect_result =
                ::connect(candidate.get(), address->ai_addr, address->ai_addrlen);
        } while (connect_result != 0 &&
                 is_interrupted(last_socket_error()));
        if (connect_result != 0) {
            const int error_code = last_socket_error();
            if (!is_connection_pending(error_code)) {
                last_error = make_error("connect", error_code);
                continue;
            }
            if (auto result =
                    wait_for_socket(candidate.get(), true, config.timeout);
                !result.has_value()) {
                last_error = result.error();
                continue;
            }
        }
        int socket_error = 0;
        socklen_t socket_error_size = sizeof(socket_error);
        if (getsockopt(candidate.get(), SOL_SOCKET, SO_ERROR,
                       reinterpret_cast<char*>(&socket_error),
                       &socket_error_size) != 0) {
            last_error = make_error("connect", last_socket_error());
            continue;
        }
        if (socket_error != 0) {
            last_error = make_error("connect", socket_error);
            continue;
        }
        if (auto result =
                set_blocking_mode(candidate.get(), true, "connect");
            !result.has_value()) {
            last_error = result.error();
            continue;
        }
        socket->adopt(candidate.release());
        return {};
    }
    return std::unexpected(last_error);
}

// Validates connection state before delegating a complete frame transmission.
// The transfer helper handles partial writes and interrupted system calls.
std::expected<void, TcpError> TcpClient::send(const BinaryFrame& frame) {
    if (!socket->valid()) {
        return std::unexpected(make_error("send", not_connected_error));
    }
    return write_all(socket->get(), frame);
}

// Validates connection state and reconstructs one complete length-prefixed frame.
// Header and payload reads tolerate TCP chunking but reject disconnects and bad lengths.
std::expected<BinaryFrame, TcpError> TcpClient::receive() {
    if (!socket->valid()) {
        return std::unexpected(make_error("receive", not_connected_error));
    }
    return read_frame(socket->get());
}

// Closes the owned connection and leaves the client in a reusable disconnected state.
// Repeated calls are harmless because ownership is cleared after the first close.
void TcpClient::close() noexcept {
    socket->reset();
}

}  // namespace stock_exchange::client

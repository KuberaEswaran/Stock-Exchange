#include <stock_exchange/gateway/gateway.hpp>

#include <array>
#include <cerrno>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <utility>

#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace stock_exchange::gateway {
namespace {

constexpr int invalid_socket = -1;
constexpr std::size_t frame_header_size = sizeof(std::uint16_t);
constexpr std::size_t socket_read_buffer_size = 4096;

using AddressList = std::unique_ptr<addrinfo, decltype(&freeaddrinfo)>;

enum class SocketReadStatus {
    bytes_read,
    would_block,
    peer_closed,
};

GatewayError makeError(std::string operation, int system_error,
                       std::string message) {
    /* Creates a GatewayError with operation name, code, and message. */
    return GatewayError{
        .operation = std::move(operation),
        .system_error = system_error,
        .message = std::move(message),
    };
}

GatewayError makeSocketError(std::string operation, int system_error) {
    /* Creates a GatewayError formatted from the errno message. */
    return makeError(std::move(operation), system_error,
                     std::strerror(system_error));
}

class OwnedSocket {
public:
    explicit OwnedSocket(int socket = invalid_socket) : socket_(socket) {
        /* Takes ownership of a socket descriptor so it closes automatically. */
    }

    ~OwnedSocket() {
        /* Closes the owned descriptor if it is still open. */
        reset();
    }

    OwnedSocket(const OwnedSocket&) = delete;
    OwnedSocket& operator=(const OwnedSocket&) = delete;

    OwnedSocket(OwnedSocket&& other) noexcept : socket_(other.release()) {
        /* Moves socket ownership from another OwnedSocket instance. */
    }

    OwnedSocket& operator=(OwnedSocket&& other) noexcept {
        /* Closes any current socket and takes ownership from other. */
        if (this != &other) {
            reset();
            socket_ = other.release();
        }
        return *this;
    }

    int get() const {
        /* Returns the underlying descriptor without giving up ownership. */
        return socket_;
    }

    int release() {
        /* Returns the descriptor and clears ownership so it is not closed. */
        const int released_socket = socket_;
        socket_ = invalid_socket;
        return released_socket;
    }

private:
    void reset() {
        /* Closes the owned descriptor if open and marks this wrapper empty. */
        if (socket_ != invalid_socket) {
            ::close(socket_);
            socket_ = invalid_socket;
        }
    }

    int socket_;
};

std::expected<AddressList, GatewayError> resolveBindAddresses(
    const GatewayConfig& config) {
    /* Parses the configured numeric bind address and port into socket addresses.
     * Disables DNS lookups so startup fails immediately on invalid literals. */

    // 1. Restrict resolution to numeric TCP addresses
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    hints.ai_flags = AI_NUMERICHOST;

    // 2. Ask the OS resolver for matching address entries
    addrinfo* raw_addresses = nullptr;
    const std::string port = std::to_string(config.port);
    const int resolve_result =
        getaddrinfo(config.bind_address.c_str(), port.c_str(), &hints,
                    &raw_addresses);
    if (resolve_result != 0) {
        return std::unexpected(
            makeError("resolve", resolve_result, gai_strerror(resolve_result)));
    }

    return AddressList{raw_addresses, freeaddrinfo};
}

std::expected<OwnedSocket, GatewayError> createListenerForAddress(
    const addrinfo& address, int listen_backlog) {
    /* Creates, binds, and starts listening on a TCP socket for one address.
     * Returns an error immediately if any socket setup step fails. */

    // 1. Create a TCP socket with close-on-exec enabled
    OwnedSocket listener_socket{
        socket(address.ai_family, address.ai_socktype | SOCK_CLOEXEC,
               address.ai_protocol)};
    if (listener_socket.get() == invalid_socket) {
        return std::unexpected(makeSocketError("socket", errno));
    }

    // 2. Allow quick rebinding after a previous listener closes
    const int reuse_address = 1;
    if (setsockopt(listener_socket.get(), SOL_SOCKET, SO_REUSEADDR,
                   &reuse_address, sizeof(reuse_address)) != 0) {
        return std::unexpected(makeSocketError("setsockopt", errno));
    }

    // 3. Bind to the target address and begin listening for connections
    if (bind(listener_socket.get(), address.ai_addr, address.ai_addrlen) != 0) {
        return std::unexpected(makeSocketError("bind", errno));
    }
    if (listen(listener_socket.get(), listen_backlog) != 0) {
        return std::unexpected(makeSocketError("listen", errno));
    }

    return listener_socket;
}

std::expected<OwnedSocket, GatewayError> createListeningSocket(
    const AddressList& addresses, int listen_backlog) {
    /* Tries each resolved address until one listening socket starts cleanly.
     * Returns the last error encountered if every candidate address fails. */
    GatewayError last_error = makeSocketError("bind", EADDRNOTAVAIL);
    for (const addrinfo* address = addresses.get(); address != nullptr;
         address = address->ai_next) {
        auto listener_result =
            createListenerForAddress(*address, listen_backlog);
        if (listener_result.has_value()) {
            return listener_result;
        }
        last_error = listener_result.error();
    }

    return std::unexpected(std::move(last_error));
}

std::expected<void, GatewayError> setNonBlocking(int socket_fd) {
    /* Marks a socket descriptor non-blocking so stale readiness cannot stall. */
    const int current_flags = fcntl(socket_fd, F_GETFL, 0);
    if (current_flags == -1) {
        return std::unexpected(makeSocketError("fcntl_getfl", errno));
    }
    if (fcntl(socket_fd, F_SETFL, current_flags | O_NONBLOCK) == -1) {
        return std::unexpected(makeSocketError("fcntl_setfl", errno));
    }
    return {};
}

std::expected<void, GatewayError> registerSocketWithEpoll(
    int epoll_descriptor, int socket_fd, std::uint32_t events) {
    /* Adds a socket descriptor and its watched events to an epoll instance. */
    epoll_event socket_event{};
    socket_event.events = events;
    socket_event.data.fd = socket_fd;
    if (epoll_ctl(epoll_descriptor, EPOLL_CTL_ADD, socket_fd,
                  &socket_event) == -1) {
        return std::unexpected(makeSocketError("epoll_ctl", errno));
    }
    return {};
}

std::expected<OwnedSocket, GatewayError> registerListenerWithEpoll(
    int listening_socket) {
    /* Switches the listener to non-blocking mode and registers it with epoll.
     * Returns the owning epoll descriptor or the failed OS step. */

    // 1. Mark the listener non-blocking so stale readiness cannot block accept
    if (const auto result = setNonBlocking(listening_socket);
        !result.has_value()) {
        return std::unexpected(result.error());
    }

    // 2. Create the epoll instance with close-on-exec enabled
    OwnedSocket epoll_descriptor{epoll_create1(EPOLL_CLOEXEC)};
    if (epoll_descriptor.get() == invalid_socket) {
        return std::unexpected(makeSocketError("epoll_create1", errno));
    }

    // 3. Watch the listening socket for incoming connection events
    if (const auto result = registerSocketWithEpoll(
            epoll_descriptor.get(), listening_socket, EPOLLIN);
        !result.has_value()) {
        return std::unexpected(result.error());
    }

    return epoll_descriptor;
}

std::expected<std::uint16_t, GatewayError> extractPortFromAddress(
    const sockaddr_storage& socket_address) {
    /* Extracts the host-order TCP port from an IPv4 or IPv6 socket address. */
    if (socket_address.ss_family == AF_INET) {
        const auto* ipv4_socket_address =
            reinterpret_cast<const sockaddr_in*>(&socket_address);
        return ntohs(ipv4_socket_address->sin_port);
    }
    if (socket_address.ss_family == AF_INET6) {
        const auto* ipv6_socket_address =
            reinterpret_cast<const sockaddr_in6*>(&socket_address);
        return ntohs(ipv6_socket_address->sin6_port);
    }
    return std::unexpected(makeSocketError("getsockname", EAFNOSUPPORT));
}

std::expected<int, GatewayError> acceptNonBlockingSocket(int listening_socket) {
    /* Accepts one non-blocking client socket, retrying if interrupted.
     * Returns invalid_socket if no client was waiting when accept ran. */
    int client_fd;
    do {
        client_fd = accept4(listening_socket, nullptr, nullptr,
                            SOCK_NONBLOCK | SOCK_CLOEXEC);
    } while (client_fd == invalid_socket && errno == EINTR);

    if (client_fd == invalid_socket) {
        const int error_code = errno;
        if (error_code == EAGAIN || error_code == EWOULDBLOCK) {
            return invalid_socket;
        }
        return std::unexpected(makeSocketError("accept", error_code));
    }
    return client_fd;
}

bool hasDisconnectEvent(std::uint32_t events) {
    /* Checks whether epoll reported hangup, peer shutdown, or socket error. */
    return (events & (EPOLLHUP | EPOLLRDHUP | EPOLLERR)) != 0;
}

std::uint16_t readBodyLength(std::uint8_t high_byte, std::uint8_t low_byte) {
    /* Decodes a two-byte big-endian frame length prefix into host order. */
    const auto length =
        (static_cast<std::uint32_t>(high_byte) << 8U) |
        static_cast<std::uint32_t>(low_byte);
    return static_cast<std::uint16_t>(length);
}

std::expected<SocketReadStatus, GatewayError> readAvailableBytes(
    int client_fd, std::vector<std::uint8_t>& buffer) {
    /* Reads one chunk of available bytes from a client socket into buffer.
     * Retries interrupted recv calls and reports close or would-block status. */

    // 1. Read into a fixed stack chunk, retrying if interrupted by a signal
    std::array<std::uint8_t, socket_read_buffer_size> chunk{};
    ssize_t bytes_read;
    do {
        bytes_read = recv(client_fd, chunk.data(), chunk.size(), 0);
    } while (bytes_read == -1 && errno == EINTR);

    // 2. Translate peer close, would-block, and real socket failures
    if (bytes_read == 0) {
        return SocketReadStatus::peer_closed;
    }
    if (bytes_read == -1) {
        const int error_code = errno;
        if (error_code == EAGAIN || error_code == EWOULDBLOCK) {
            return SocketReadStatus::would_block;
        }
        return std::unexpected(makeSocketError("recv", error_code));
    }

    // 3. Append only the bytes actually received to the connection buffer
    const auto chunk_size = static_cast<std::size_t>(bytes_read);
    const auto chunk_bytes = std::span{chunk}.first(chunk_size);
    buffer.insert(buffer.end(), chunk_bytes.begin(), chunk_bytes.end());
    return SocketReadStatus::bytes_read;
}

void dispatchCompleteFrames(std::vector<std::uint8_t>& buffer,
                            SessionId session_id,
                            const FrameHandler& frame_handler) {
    /* Extracts every complete length-prefixed frame currently in buffer.
     * Leaves any partial trailing bytes buffered for the next socket read. */
    while (buffer.size() >= frame_header_size) {
        // 1. Wait until the full length-prefixed frame has arrived
        const std::size_t frame_size =
            frame_header_size + readBodyLength(buffer[0], buffer[1]);
        if (buffer.size() < frame_size) {
            return;
        }

        // 2. Move the complete frame out and deliver it with its SessionId
        const auto frame_end =
            buffer.begin() +
            static_cast<Frame::difference_type>(frame_size);
        Frame frame{buffer.begin(), frame_end};
        buffer.erase(buffer.begin(), frame_end);
        frame_handler(session_id, std::move(frame));
    }
}

}  // namespace

class Gateway::ClientConnection {
public:
    ClientConnection(OwnedSocket socket, SessionId session_id)
        : socket_(std::move(socket)), session_id_(session_id) {
        /* Stores the socket, routing SessionId, and read buffer for one client. */
    }

    OwnedSocket socket_;
    SessionId session_id_;
    std::vector<std::uint8_t> read_buffer_;
};

Gateway::Gateway(GatewayConfig config) : config_(std::move(config)) {
    /* Creates a stopped Gateway with the given listener configuration. */
}

Gateway::~Gateway() {
    /* Closes all client sockets, epoll descriptor, and listener socket. */
    close();
}

std::expected<void, GatewayError> Gateway::start() {
    /* Resolves the bind address, opens the listener socket, and enables epoll.
     * Returns an error if already started, misconfigured, or any OS call fails. */

    // 1. Reject double starts and non-positive listen backlogs
    if (listening_socket_ != invalid_socket ||
        epoll_descriptor_ != invalid_socket) {
        return std::unexpected(makeSocketError("start", EALREADY));
    }
    if (config_.listen_backlog <= 0) {
        return std::unexpected(
            makeError("listen", EINVAL, "listen backlog must be positive"));
    }

    // 2. Resolve bind addresses and create the listening socket
    auto addresses_result = resolveBindAddresses(config_);
    if (!addresses_result.has_value()) {
        return std::unexpected(addresses_result.error());
    }

    auto listener_result =
        createListeningSocket(*addresses_result, config_.listen_backlog);
    if (!listener_result.has_value()) {
        return std::unexpected(listener_result.error());
    }

    // 3. Register the listener socket with epoll
    auto epoll_result = registerListenerWithEpoll(listener_result->get());
    if (!epoll_result.has_value()) {
        return std::unexpected(epoll_result.error());
    }

    // 4. Commit ownership only after every setup step succeeds
    listening_socket_ = listener_result->release();
    epoll_descriptor_ = epoll_result->release();
    return {};
}

std::expected<std::uint16_t, GatewayError> Gateway::listeningPort() const {
    /* Queries the OS for the TCP port bound to the active listening socket.
     * Returns the port in host byte order. */

    // 1. Ensure the listener socket is active
    if (listening_socket_ == invalid_socket) {
        return std::unexpected(makeSocketError("getsockname", ENOTCONN));
    }

    // 2. Read the bound socket address from the kernel
    sockaddr_storage socket_address{};
    socklen_t socket_address_length = sizeof(socket_address);
    if (getsockname(listening_socket_,
                    reinterpret_cast<sockaddr*>(&socket_address),
                    &socket_address_length) != 0) {
        return std::unexpected(makeSocketError("getsockname", errno));
    }

    // 3. Extract the host-order port for IPv4 or IPv6
    return extractPortFromAddress(socket_address);
}

std::optional<GatewayError> Gateway::validateProcessRequest(
    std::chrono::milliseconds timeout,
    const FrameHandler& frame_handler) const {
    /* Checks gateway state, frame callback, and timeout before epoll_wait. */
    if (listening_socket_ == invalid_socket ||
        epoll_descriptor_ == invalid_socket) {
        return makeSocketError("accept", ENOTCONN);
    }
    if (!frame_handler) {
        return makeSocketError("process", EINVAL);
    }
    if (timeout.count() < 0 ||
        timeout.count() > std::numeric_limits<int>::max()) {
        return makeSocketError("epoll_wait", EINVAL);
    }
    return std::nullopt;
}

std::expected<bool, GatewayError> Gateway::dispatchEvent(
    int event_fd, std::uint32_t events, const FrameHandler& frame_handler) {
    /* Routes one ready epoll event to either client accept or socket reading. */
    if (event_fd == listening_socket_) {
        return acceptClient();
    }
    return handleClientEvent(event_fd, events, frame_handler);
}

std::expected<bool, GatewayError> Gateway::processOneEvent(
    std::chrono::milliseconds timeout, const FrameHandler& frame_handler) {
    /* Waits up to timeout for epoll activity and dispatches ready sockets.
     * Returns true if at least one event was handled, or false on timeout. */

    // 1. Validate gateway state, callback, and timeout bounds
    if (const auto error = validateProcessRequest(timeout, frame_handler)) {
        return std::unexpected(*error);
    }

    // 2. Wait for ready descriptors from epoll
    constexpr int max_events = 16;
    std::array<epoll_event, max_events> events{};
    const int event_count = epoll_wait(epoll_descriptor_, events.data(),
                                       max_events,
                                       static_cast<int>(timeout.count()));
    if (event_count == 0) {
        return false;
    }
    if (event_count == -1) {
        return std::unexpected(makeSocketError("epoll_wait", errno));
    }

    // 3. Dispatch each ready accept or client read event
    bool handled_event = false;
    for (int event_index = 0; event_index < event_count; ++event_index) {
        const auto result =
            dispatchEvent(events[event_index].data.fd,
                          events[event_index].events, frame_handler);
        if (!result.has_value()) {
            return std::unexpected(result.error());
        }
        if (result.value()) {
            handled_event = true;
        }
    }

    return handled_event;
}

std::expected<bool, GatewayError> Gateway::acceptClient() {
    /* Accepts one incoming TCP client and tracks it under a new SessionId.
     * Returns false if the readiness event went stale and no client waited. */

    // 1. Accept one non-blocking client socket
    const auto client_result = acceptNonBlockingSocket(listening_socket_);
    if (!client_result.has_value()) {
        return std::unexpected(client_result.error());
    }
    const int client_fd = client_result.value();
    if (client_fd == invalid_socket) {
        return false;
    }

    // 2. Ensure session IDs have not wrapped before creating the connection
    OwnedSocket accepted_socket{client_fd};
    if (next_session_id_ == 0) {
        return std::unexpected(makeSocketError("accept", EOVERFLOW));
    }
    auto connection = std::make_unique<ClientConnection>(
        std::move(accepted_socket), next_session_id_);

    // 3. Register the new client socket with epoll for reads and peer close
    if (const auto result = registerSocketWithEpoll(
            epoll_descriptor_, client_fd, EPOLLIN | EPOLLRDHUP);
        !result.has_value()) {
        return std::unexpected(result.error());
    }

    // 4. Store the connection and advance the routing SessionId counter
    const bool inserted =
        client_connections_.emplace(client_fd, std::move(connection)).second;
    if (!inserted) {
        return std::unexpected(makeSocketError("epoll_ctl", EEXIST));
    }
    ++next_session_id_;
    return true;
}

std::expected<bool, GatewayError> Gateway::handleClientEvent(
    int client_fd, std::uint32_t events, const FrameHandler& frame_handler) {
    /* Drains all readable bytes from one client and delivers complete frames.
     * Removes the connection when the peer closes or a socket error occurs. */

    // 1. Find the active connection record for this descriptor
    const auto connection_entry = client_connections_.find(client_fd);
    if (connection_entry == client_connections_.end()) {
        return false;
    }

    // 2. Keep reading until the socket would block, closes, or fails
    auto& connection = *connection_entry->second;
    while (true) {
        auto read_result =
            readAvailableBytes(client_fd, connection.read_buffer_);
        if (!read_result.has_value()) {
            client_connections_.erase(connection_entry);
            return std::unexpected(read_result.error());
        }

        if (read_result.value() == SocketReadStatus::bytes_read) {
            dispatchCompleteFrames(connection.read_buffer_,
                                   connection.session_id_, frame_handler);
            continue;
        }
        if (read_result.value() == SocketReadStatus::peer_closed ||
            hasDisconnectEvent(events)) {
            client_connections_.erase(connection_entry);
        }
        return true;
    }
}

void Gateway::close() noexcept {
    /* Closes every active client connection, epoll descriptor, and listener.
     * Safe to call repeatedly without leaking or double-closing descriptors. */

    // 1. Drop client connections first so their sockets close cleanly
    client_connections_.clear();

    // 2. Close the epoll descriptor if open
    if (epoll_descriptor_ != invalid_socket) {
        ::close(epoll_descriptor_);
        epoll_descriptor_ = invalid_socket;
    }

    // 3. Close the listening socket if open
    if (listening_socket_ != invalid_socket) {
        ::close(listening_socket_);
        listening_socket_ = invalid_socket;
    }
}

}  // namespace stock_exchange::gateway

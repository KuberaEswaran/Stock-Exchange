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

GatewayError make_error(std::string operation, int system_error,
                        std::string message) {
    return GatewayError{
        .operation = std::move(operation),
        .system_error = system_error,
        .message = std::move(message),
    };
}

GatewayError make_socket_error(std::string operation, int system_error) {
    return make_error(std::move(operation), system_error,
                      std::strerror(system_error));
}

class OwnedSocket {
public:
    explicit OwnedSocket(int socket = invalid_socket) : socket_(socket) {}
    ~OwnedSocket() { reset(); }

    OwnedSocket(const OwnedSocket&) = delete;
    OwnedSocket& operator=(const OwnedSocket&) = delete;
    OwnedSocket(OwnedSocket&& other) noexcept : socket_(other.release()) {}
    OwnedSocket& operator=(OwnedSocket&& other) noexcept {
        if (this != &other) {
            reset();
            socket_ = other.release();
        }
        return *this;
    }

    int get() const { return socket_; }

    int release() {
        const int released_socket = socket_;
        socket_ = invalid_socket;
        return released_socket;
    }

private:
    void reset() {
        if (socket_ != invalid_socket) {
            ::close(socket_);
            socket_ = invalid_socket;
        }
    }

    int socket_;
};

std::expected<AddressList, GatewayError> resolve_bind_addresses(
    const GatewayConfig& config) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    // Bind addresses are numeric literals; do not perform DNS lookups.
    hints.ai_flags = AI_NUMERICHOST;

    addrinfo* raw_addresses = nullptr;
    const std::string port = std::to_string(config.port);
    const int resolve_result =
        getaddrinfo(config.bind_address.c_str(), port.c_str(), &hints,
                    &raw_addresses);
    if (resolve_result != 0) {
        return std::unexpected(make_error(
            "resolve", resolve_result, gai_strerror(resolve_result)));
    }

    return AddressList{raw_addresses, freeaddrinfo};
}

std::expected<OwnedSocket, GatewayError> create_listener_for_address(
    const addrinfo& address, int listen_backlog) {
    OwnedSocket listener_socket{
        socket(address.ai_family, address.ai_socktype | SOCK_CLOEXEC,
               address.ai_protocol)};
    if (listener_socket.get() == invalid_socket) {
        return std::unexpected(make_socket_error("socket", errno));
    }

    // Reuse the local address after a previous listener has closed.
    const int reuse_address = 1;
    if (setsockopt(listener_socket.get(), SOL_SOCKET, SO_REUSEADDR, &reuse_address,
                   sizeof(reuse_address)) != 0) {
        return std::unexpected(make_socket_error("setsockopt", errno));
    }

    if (bind(listener_socket.get(), address.ai_addr, address.ai_addrlen) != 0) {
        return std::unexpected(make_socket_error("bind", errno));
    }

    if (listen(listener_socket.get(), listen_backlog) != 0) {
        return std::unexpected(make_socket_error("listen", errno));
    }

    return listener_socket;
}

std::expected<OwnedSocket, GatewayError> create_listening_socket(
    const AddressList& addresses, int listen_backlog) {
    GatewayError last_error = make_socket_error("bind", EADDRNOTAVAIL);
    for (const addrinfo* address = addresses.get(); address != nullptr;
         address = address->ai_next) {
        auto listener_result =
            create_listener_for_address(*address, listen_backlog);
        if (listener_result.has_value()) {
            return listener_result;
        }
        last_error = listener_result.error();
    }

    return std::unexpected(std::move(last_error));
}

std::expected<OwnedSocket, GatewayError> register_listener_with_epoll(
    int listening_socket) {
    // A readiness notification can become stale, so accept must not block.
    const int current_flags = fcntl(listening_socket, F_GETFL, 0);
    if (current_flags == -1) {
        return std::unexpected(make_socket_error("fcntl_getfl", errno));
    }
    if (fcntl(listening_socket, F_SETFL, current_flags | O_NONBLOCK) == -1) {
        return std::unexpected(make_socket_error("fcntl_setfl", errno));
    }

    OwnedSocket epoll_descriptor{epoll_create1(EPOLL_CLOEXEC)};
    if (epoll_descriptor.get() == invalid_socket) {
        return std::unexpected(make_socket_error("epoll_create1", errno));
    }

    epoll_event listener_event{};
    listener_event.events = EPOLLIN;
    listener_event.data.fd = listening_socket;
    if (epoll_ctl(epoll_descriptor.get(), EPOLL_CTL_ADD, listening_socket,
                  &listener_event) == -1) {
        return std::unexpected(make_socket_error("epoll_ctl", errno));
    }

    return epoll_descriptor;
}

enum class SocketReadStatus {
    bytes_read,
    would_block,
    peer_closed,
};

std::expected<SocketReadStatus, GatewayError> read_available_bytes(
    int client_fd, std::vector<std::uint8_t>& buffer);
void dispatch_complete_frames(std::vector<std::uint8_t>& buffer,
                              SessionId session_id,
                              const FrameHandler& frame_handler);
std::uint16_t read_body_length(std::uint8_t high_byte,
                               std::uint8_t low_byte);

}  // namespace

class Gateway::ClientConnection {
public:
    ClientConnection(OwnedSocket socket, SessionId session_id)
        : socket_(std::move(socket)), session_id_(session_id) {}

    OwnedSocket socket_;
    SessionId session_id_;
    std::vector<std::uint8_t> read_buffer_;
};

Gateway::Gateway(GatewayConfig config) : config_(std::move(config)) {}

Gateway::~Gateway() {
    close();
}

std::expected<void, GatewayError> Gateway::start() {
    if (listening_socket_ != invalid_socket ||
        epoll_descriptor_ != invalid_socket) {
        return std::unexpected(make_socket_error("start", EALREADY));
    }
    if (config_.listen_backlog <= 0) {
        return std::unexpected(make_error(
            "listen", EINVAL, "listen backlog must be positive"));
    }

    auto addresses_result = resolve_bind_addresses(config_);
    if (!addresses_result.has_value()) {
        return std::unexpected(addresses_result.error());
    }

    auto listener_result =
        create_listening_socket(*addresses_result, config_.listen_backlog);
    if (!listener_result.has_value()) {
        return std::unexpected(listener_result.error());
    }

    auto epoll_result = register_listener_with_epoll(listener_result->get());
    if (!epoll_result.has_value()) {
        return std::unexpected(epoll_result.error());
    }

    listening_socket_ = listener_result->release();
    epoll_descriptor_ = epoll_result->release();
    return {};
}

std::expected<std::uint16_t, GatewayError> Gateway::listeningPort() const {
    if (listening_socket_ == invalid_socket) {
        return std::unexpected(
            make_socket_error("getsockname", ENOTCONN));
    }

    sockaddr_storage socket_address{};
    socklen_t socket_address_length = sizeof(socket_address);
    if (getsockname(listening_socket_,
                    reinterpret_cast<sockaddr*>(&socket_address),
                    &socket_address_length) != 0) {
        return std::unexpected(make_socket_error("getsockname", errno));
    }

    // Check the family before treating generic storage as a concrete address.
    // Ports use network byte order; return the host-order value.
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

    return std::unexpected(
        make_socket_error("getsockname", EAFNOSUPPORT));
}

std::expected<bool, GatewayError> Gateway::processOneEvent(
    std::chrono::milliseconds timeout, const FrameHandler& frame_handler) {
    if (listening_socket_ == invalid_socket ||
        epoll_descriptor_ == invalid_socket) {
        return std::unexpected(make_socket_error("accept", ENOTCONN));
    }
    if (!frame_handler) {
        return std::unexpected(make_socket_error("process", EINVAL));
    }
    if (timeout.count() < 0 ||
        timeout.count() > std::numeric_limits<int>::max()) {
        return std::unexpected(make_socket_error("epoll_wait", EINVAL));
    }

    constexpr int max_events = 16;
    std::array<epoll_event, max_events> events{};
    const int event_count = epoll_wait(
        epoll_descriptor_, events.data(), max_events,
        static_cast<int>(timeout.count()));
    if (event_count == 0) {
        return false;
    }
    if (event_count == -1) {
        return std::unexpected(make_socket_error("epoll_wait", errno));
    }

    bool handled_event = false;
    for (int event_index = 0; event_index < event_count; ++event_index) {
        const int event_fd = events[event_index].data.fd;
        if (event_fd == listening_socket_) {
            auto accept_result = acceptClient();
            if (!accept_result.has_value()) {
                return std::unexpected(accept_result.error());
            }
            if (!accept_result.value()) {
                continue;
            }
            handled_event = true;
            continue;
        }

        auto client_result = handleClientEvent(
            event_fd, events[event_index].events,
            frame_handler);
        if (!client_result.has_value()) {
            return std::unexpected(client_result.error());
        }
        if (client_result.value()) {
            handled_event = true;
        }
    }

    return handled_event;
}

std::expected<bool, GatewayError> Gateway::acceptClient() {
    int client_fd;
    do {
        client_fd = accept4(listening_socket_, nullptr, nullptr,
                            SOCK_NONBLOCK | SOCK_CLOEXEC);
    } while (client_fd == invalid_socket && errno == EINTR);

    if (client_fd == invalid_socket) {
        const int error_code = errno;
        // Listener readiness can become stale before accept runs.
        if (error_code == EAGAIN || error_code == EWOULDBLOCK) {
            return false;
        }
        return std::unexpected(make_socket_error("accept", error_code));
    }

    OwnedSocket accepted_socket{client_fd};
    if (next_session_id_ == 0) {
        return std::unexpected(make_socket_error("accept", EOVERFLOW));
    }

    auto connection = std::make_unique<ClientConnection>(
        std::move(accepted_socket), next_session_id_);

    epoll_event client_event{};
    client_event.events = EPOLLIN | EPOLLRDHUP;
    client_event.data.fd = client_fd;
    if (epoll_ctl(epoll_descriptor_, EPOLL_CTL_ADD, client_fd,
                  &client_event) == -1) {
        return std::unexpected(make_socket_error("epoll_ctl", errno));
    }

    const bool inserted =
        client_connections_.emplace(client_fd, std::move(connection)).second;
    if (!inserted) {
        return std::unexpected(make_socket_error("epoll_ctl", EEXIST));
    }
    ++next_session_id_;
    return true;
}

std::expected<bool, GatewayError> Gateway::handleClientEvent(
    int client_fd, std::uint32_t events,
    const FrameHandler& frame_handler) {
    const auto it = client_connections_.find(client_fd);
    if (it == client_connections_.end()) {
        return false;
    }

    auto& connection = *it->second;
    while (true) {
        auto read_result =
            read_available_bytes(client_fd, connection.read_buffer_);
        if (!read_result.has_value()) {
            client_connections_.erase(it);
            return std::unexpected(read_result.error());
        }

        switch (read_result.value()) {
            case SocketReadStatus::bytes_read:
                dispatch_complete_frames(connection.read_buffer_,
                                         connection.session_id_, frame_handler);
                break;
            case SocketReadStatus::would_block:
                if ((events & (EPOLLHUP | EPOLLRDHUP | EPOLLERR)) != 0) {
                    client_connections_.erase(it);
                }
                return true;
            case SocketReadStatus::peer_closed:
                client_connections_.erase(it);
                return true;
        }
    }
}

namespace {

std::expected<SocketReadStatus, GatewayError> read_available_bytes(
    int client_fd, std::vector<std::uint8_t>& buffer) {
    std::array<std::uint8_t, socket_read_buffer_size> chunk{};
    ssize_t bytes_read;
    do {
        bytes_read = recv(client_fd, chunk.data(), chunk.size(), 0);
    } while (bytes_read == -1 && errno == EINTR);

    if (bytes_read == 0) {
        return SocketReadStatus::peer_closed;
    }
    if (bytes_read == -1) {
        const int error_code = errno;
        if (error_code == EAGAIN || error_code == EWOULDBLOCK) {
            return SocketReadStatus::would_block;
        }
        return std::unexpected(make_socket_error("recv", error_code));
    }

    const auto chunk_size = static_cast<std::size_t>(bytes_read);
    const auto chunk_bytes = std::span{chunk}.first(chunk_size);
    buffer.insert(buffer.end(), chunk_bytes.begin(), chunk_bytes.end());
    return SocketReadStatus::bytes_read;
}

void dispatch_complete_frames(std::vector<std::uint8_t>& buffer,
                              SessionId session_id,
                              const FrameHandler& frame_handler) {
    while (buffer.size() >= frame_header_size) {
        const std::size_t frame_size =
            frame_header_size + read_body_length(buffer[0], buffer[1]);
        if (buffer.size() < frame_size) {
            return;
        }

        const auto frame_end =
            buffer.begin() +
            static_cast<Frame::difference_type>(frame_size);
        Frame frame{buffer.begin(), frame_end};
        buffer.erase(buffer.begin(), frame_end);
        frame_handler(session_id, std::move(frame));
    }
}

std::uint16_t read_body_length(std::uint8_t high_byte,
                               std::uint8_t low_byte) {
    // The frame length prefix is big-endian.
    const auto length =
        (static_cast<std::uint32_t>(high_byte) << 8U) |
        static_cast<std::uint32_t>(low_byte);
    return static_cast<std::uint16_t>(length);
}

}  // namespace

void Gateway::close() noexcept {
    client_connections_.clear();
    if (epoll_descriptor_ != invalid_socket) {
        ::close(epoll_descriptor_);
        epoll_descriptor_ = invalid_socket;
    }
    if (listening_socket_ != invalid_socket) {
        ::close(listening_socket_);
        listening_socket_ = invalid_socket;
    }
}

}  // namespace stock_exchange::gateway

#include <stock_exchange/gateway/gateway.hpp>

#include <cerrno>
#include <cstring>
#include <limits>
#include <memory>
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

}  // namespace

class Gateway::ClientConnection {
public:
    explicit ClientConnection(OwnedSocket socket)
        : socket_(std::move(socket)) {}

private:
    OwnedSocket socket_;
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

std::expected<bool, GatewayError> Gateway::acceptOneClient(
    std::chrono::milliseconds timeout) {
    if (listening_socket_ == invalid_socket ||
        epoll_descriptor_ == invalid_socket) {
        return std::unexpected(make_socket_error("accept", ENOTCONN));
    }
    if (timeout.count() < 0 ||
        timeout.count() > std::numeric_limits<int>::max()) {
        return std::unexpected(make_socket_error("epoll_wait", EINVAL));
    }

    epoll_event event{};
    const int event_count =
        epoll_wait(epoll_descriptor_, &event, 1,
                   static_cast<int>(timeout.count()));
    if (event_count == 0) {
        return false;
    }
    if (event_count == -1) {
        return std::unexpected(make_socket_error("epoll_wait", errno));
    }
    if (event.data.fd != listening_socket_ ||
        (event.events & EPOLLIN) == 0) {
        return std::unexpected(
            make_socket_error("epoll_wait", EPROTO));
    }

    int client_socket;
    // Retry an interrupted accept; the syscall has not completed in that case.
    do {
        client_socket = accept4(listening_socket_, nullptr, nullptr,
                                SOCK_NONBLOCK | SOCK_CLOEXEC);
    } while (client_socket == invalid_socket && errno == EINTR);

    if (client_socket == invalid_socket) {
        const int error_code = errno;
        // Readiness may have gone stale, leaving no connection to accept.
        if (error_code == EAGAIN || error_code == EWOULDBLOCK) {
            return false;
        }
        return std::unexpected(make_socket_error("accept", error_code));
    }

    OwnedSocket accepted_socket{client_socket};
    auto connection =
        std::make_unique<ClientConnection>(std::move(accepted_socket));
    // Keep ownership until close() so the connection survives this call.
    client_connections_.push_back(std::move(connection));
    return true;
}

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

#include <stock_exchange/gateway/gateway.hpp>

#include <cerrno>
#include <cstring>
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

std::expected<OwnedSocket, GatewayError> create_listening_socket(
    const addrinfo& address, int listen_backlog) {
    // Create a TCP socket for this resolved address.
    OwnedSocket listener_socket{
        socket(address.ai_family, address.ai_socktype, address.ai_protocol)};
    if (listener_socket.get() == invalid_socket) {
        return std::unexpected(make_socket_error("socket", errno));
    }

    // Allow the address to be reused after a previous listener closes.
    const int reuse_address = 1;
    if (setsockopt(listener_socket.get(), SOL_SOCKET, SO_REUSEADDR, &reuse_address,
                   sizeof(reuse_address)) != 0) {
        return std::unexpected(make_socket_error("setsockopt", errno));
    }

    // Bind this socket to the configured local address and port.
    if (bind(listener_socket.get(), address.ai_addr, address.ai_addrlen) != 0) {
        return std::unexpected(make_socket_error("bind", errno));
    }

    // Start listening for incoming connection requests.
    if (listen(listener_socket.get(), listen_backlog) != 0) {
        return std::unexpected(make_socket_error("listen", errno));
    }

    return listener_socket;
}

std::expected<OwnedSocket, GatewayError> register_listener_with_epoll(
    int listening_socket) {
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

    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    hints.ai_flags = AI_NUMERICHOST;

    addrinfo* raw_addresses = nullptr;
    const std::string port = std::to_string(config_.port);
    const int resolve_result =
        getaddrinfo(config_.bind_address.c_str(), port.c_str(), &hints,
                    &raw_addresses);
    if (resolve_result != 0) {
        return std::unexpected(make_error(
            "resolve", resolve_result, gai_strerror(resolve_result)));
    }
    std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> addresses{
        raw_addresses, freeaddrinfo};

    GatewayError last_error =
        make_socket_error("bind", EADDRNOTAVAIL);
    for (addrinfo* address_info = addresses.get(); address_info != nullptr;
         address_info = address_info->ai_next) {
        auto listener_result =
            create_listening_socket(*address_info, config_.listen_backlog);
        if (!listener_result.has_value()) {
            last_error = listener_result.error();
            continue;
        }

        auto epoll_descriptor =
            register_listener_with_epoll(listener_result->get());
        if (!epoll_descriptor.has_value()) {
            return std::unexpected(epoll_descriptor.error());
        }

        listening_socket_ = listener_result->release();
        epoll_descriptor_ = epoll_descriptor->release();
        return {};
    }

    return std::unexpected(std::move(last_error));
}

void Gateway::close() noexcept {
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

#include <stock_exchange/gateway/socket_utils.hpp>

#include <cerrno>
#include <cstring>
#include <utility>

#include <fcntl.h>
#include <netinet/in.h>
#include <sys/epoll.h>
#include <unistd.h>

namespace stock_exchange::gateway {
namespace {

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

}  // namespace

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

OwnedSocket::OwnedSocket(int socket) : socket_(socket) {
    /* Takes ownership of a socket descriptor so it closes automatically. */
}

OwnedSocket::~OwnedSocket() {
    /* Closes the owned descriptor if it is still open. */
    reset();
}

OwnedSocket::OwnedSocket(OwnedSocket&& other) noexcept
    : socket_(other.release()) {
    /* Moves socket ownership from another OwnedSocket instance. */
}

OwnedSocket& OwnedSocket::operator=(OwnedSocket&& other) noexcept {
    /* Closes any current socket and takes ownership from other. */
    if (this != &other) {
        reset();
        socket_ = other.release();
    }
    return *this;
}

int OwnedSocket::get() const {
    /* Returns the underlying descriptor without giving up ownership. */
    return socket_;
}

int OwnedSocket::release() {
    /* Returns the descriptor and clears ownership so it is not closed. */
    const int released_socket = socket_;
    socket_ = invalid_socket;
    return released_socket;
}

void OwnedSocket::reset() {
    /* Closes the owned descriptor if open and marks this wrapper empty. */
    if (socket_ != invalid_socket) {
        ::close(socket_);
        socket_ = invalid_socket;
    }
}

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

std::expected<void, GatewayError> modifySocketEpollEvents(
    int epoll_descriptor, int socket_fd, std::uint32_t events) {
    /* Updates the watched epoll event mask for an already-registered socket. */
    epoll_event socket_event{};
    socket_event.events = events;
    socket_event.data.fd = socket_fd;
    if (epoll_ctl(epoll_descriptor, EPOLL_CTL_MOD, socket_fd,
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

}  // namespace stock_exchange::gateway

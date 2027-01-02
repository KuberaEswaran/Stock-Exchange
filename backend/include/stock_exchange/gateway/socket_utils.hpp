#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <string>

#include <netdb.h>
#include <sys/socket.h>

#include <stock_exchange/gateway/gateway_config.hpp>
#include <stock_exchange/gateway/gateway_error.hpp>

namespace stock_exchange::gateway {

inline constexpr int invalid_socket = -1;

using AddressList = std::unique_ptr<addrinfo, decltype(&freeaddrinfo)>;

GatewayError makeError(std::string operation, int system_error,
                       std::string message);
GatewayError makeSocketError(std::string operation, int system_error);

// Owns a POSIX socket or epoll descriptor and closes it automatically.
class OwnedSocket {
public:
    explicit OwnedSocket(int socket = invalid_socket);
    ~OwnedSocket();

    OwnedSocket(const OwnedSocket&) = delete;
    OwnedSocket& operator=(const OwnedSocket&) = delete;
    OwnedSocket(OwnedSocket&& other) noexcept;
    OwnedSocket& operator=(OwnedSocket&& other) noexcept;

    int get() const;
    // Transfers ownership to the caller so this wrapper will not close it.
    int release();

private:
    void reset();

    int socket_;
};

// Numeric IP literals only; DNS lookups are disabled.
std::expected<AddressList, GatewayError> resolveBindAddresses(
    const GatewayConfig& config);
std::expected<OwnedSocket, GatewayError> createListeningSocket(
    const AddressList& addresses, int listen_backlog);
std::expected<void, GatewayError> setNonBlocking(int socket_fd);
std::expected<void, GatewayError> registerSocketWithEpoll(
    int epoll_descriptor, int socket_fd, std::uint32_t events);
std::expected<void, GatewayError> modifySocketEpollEvents(
    int epoll_descriptor, int socket_fd, std::uint32_t events);
std::expected<OwnedSocket, GatewayError> registerListenerWithEpoll(
    int listening_socket);
std::expected<std::uint16_t, GatewayError> extractPortFromAddress(
    const sockaddr_storage& socket_address);
// Returns invalid_socket if no client was waiting (EAGAIN/EWOULDBLOCK).
std::expected<int, GatewayError> acceptNonBlockingSocket(int listening_socket);
bool hasDisconnectEvent(std::uint32_t events);

}  // namespace stock_exchange::gateway

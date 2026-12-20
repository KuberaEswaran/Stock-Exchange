#pragma once

#include <chrono>
#include <expected>
#include <memory>
#include <vector>

#include <stock_exchange/gateway/gateway_config.hpp>
#include <stock_exchange/gateway/gateway_error.hpp>

namespace stock_exchange::gateway {

class Gateway {
public:
    explicit Gateway(GatewayConfig config = {});
    ~Gateway();

    Gateway(const Gateway&) = delete;
    Gateway& operator=(const Gateway&) = delete;

    std::expected<void, GatewayError> start();
    // Returns the listening port, including the OS-assigned port when configured
    // as zero.
    std::expected<std::uint16_t, GatewayError> listeningPort() const;
    // Waits up to timeout. True means one client was accepted; false means none
    // was ready.
    std::expected<bool, GatewayError> acceptOneClient(
        std::chrono::milliseconds timeout);
    void close() noexcept;

private:
    class ClientConnection;

    GatewayConfig config_;
    int listening_socket_{-1};
    int epoll_descriptor_{-1};
    std::vector<std::unique_ptr<ClientConnection>> client_connections_;
};

}  // namespace stock_exchange::gateway

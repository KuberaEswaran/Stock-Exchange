#pragma once

#include <expected>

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
    void close() noexcept;

private:
    GatewayConfig config_;
    int listening_socket_{-1};
    int epoll_descriptor_{-1};
};

}  // namespace stock_exchange::gateway

#pragma once

#include <cstdint>
#include <string>

#include <sys/socket.h>

namespace stock_exchange::gateway {

struct GatewayConfig {
    // Must be a numeric IPv4 or IPv6 address.
    std::string bind_address{"127.0.0.1"};
    std::uint16_t port{9000};
    int listen_backlog{SOMAXCONN};
};

}  // namespace stock_exchange::gateway

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include <sys/socket.h>

namespace stock_exchange::gateway {

struct GatewayConfig {
    // Must be a numeric IPv4 or IPv6 address.
    std::string bind_address{"127.0.0.1"};
    std::uint16_t port{9000};
    int listen_backlog{SOMAXCONN};
    // Slow clients exceeding this queued outbound cap are disconnected.
    std::size_t max_write_buffer_bytes{1024 * 1024};
};

}  // namespace stock_exchange::gateway

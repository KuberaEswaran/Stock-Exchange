#pragma once

#include <chrono>
#include <cstdint>
#include <string>

namespace stock_exchange::client {

struct TcpClientConfig {
    std::string host{"127.0.0.1"};
    std::uint16_t port{9000};
    std::chrono::milliseconds timeout{std::chrono::seconds{5}};
};

}  // namespace stock_exchange::client

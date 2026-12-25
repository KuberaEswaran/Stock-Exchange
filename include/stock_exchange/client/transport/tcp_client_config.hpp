#pragma once

#include <chrono>
#include <cstdint>
#include <string>

#include <stock_exchange/matching_core/domain_types.hpp>

namespace stock_exchange::client {

struct TcpClientConfig {
    std::string host{"127.0.0.1"};
    std::uint16_t port{9000};
    std::chrono::milliseconds timeout{std::chrono::seconds{5}};
    matching_core::TraderId trader_id{1};
};

}  // namespace stock_exchange::client

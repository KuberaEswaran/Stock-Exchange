#pragma once

#include <optional>
#include <string>
#include <string_view>

#include <stock_exchange/matching_core/order.hpp>

namespace stock_exchange::client {

struct OrderRequest {
    matching_core::TraderId trader_id{};
    matching_core::Side side{};
    std::string ticker;
    matching_core::PriceTicks price{};
    matching_core::Quantity quantity{};
    matching_core::ClientOrderId client_order_id{};
};

std::optional<matching_core::Side> parseSide(std::string_view side);
std::optional<std::string> parseTicker(std::string_view ticker);

}  // namespace stock_exchange::client

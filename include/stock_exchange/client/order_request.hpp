#pragma once

#include <optional>
#include <string_view>

#include <stock_exchange/matching_core/order.hpp>

namespace stock_exchange::client {

struct OrderRequest {
    matching_core::Side side{};
    matching_core::SymbolId symbol{};
    matching_core::PriceTicks price{};
    matching_core::Quantity quantity{};
    matching_core::ClientOrderId client_order_id{};
};

std::optional<matching_core::Side> parseSide(std::string_view side);

}  // namespace stock_exchange::client

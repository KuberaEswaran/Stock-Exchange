#include <stock_exchange/client/protocol/order_request.hpp>

namespace stock_exchange::client {

std::optional<matching_core::Side> parseSide(std::string_view side) {
    if (side == "buy") {
        return matching_core::Side::buy;
    }
    if (side == "sell") {
        return matching_core::Side::sell;
    }
    return std::nullopt;
}

}  // namespace stock_exchange::client

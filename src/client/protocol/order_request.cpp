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

std::optional<std::string> parseTicker(std::string_view ticker) {
    if (ticker.empty() || ticker.size() > 4) {
        return std::nullopt;
    }

    std::string normalized_ticker;
    normalized_ticker.reserve(ticker.size());
    for (char character : ticker) {
        if (character >= 'a' && character <= 'z') {
            character = static_cast<char>(character - 'a' + 'A');
        }

        const bool is_uppercase_letter =
            character >= 'A' && character <= 'Z';
        const bool is_digit = character >= '0' && character <= '9';
        if (!is_uppercase_letter && !is_digit) {
            return std::nullopt;
        }

        normalized_ticker.push_back(character);
    }

    return normalized_ticker;
}

}  // namespace stock_exchange::client

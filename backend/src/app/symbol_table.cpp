#include <stock_exchange/app/symbol_table.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>

namespace stock_exchange::app {
namespace {

std::optional<protocol::TickerBytes> toTickerBytes(std::string_view ticker) {
    /* Validates 1-4 uppercase ASCII letters/digits and right-pads with NUL bytes. */
    if (ticker.empty() || ticker.size() > 4) {
        return std::nullopt;
    }
    protocol::TickerBytes bytes{};
    for (std::size_t index = 0; index < ticker.size(); ++index) {
        const auto character = static_cast<std::uint8_t>(ticker[index]);
        const bool is_upper = character >= 'A' && character <= 'Z';
        const bool is_digit = character >= '0' && character <= '9';
        if (!is_upper && !is_digit) {
            return std::nullopt;
        }
        bytes[index] = character;
    }
    return bytes;
}

}  // namespace

std::size_t SymbolTable::TickerHash::operator()(
    const protocol::TickerBytes& ticker) const noexcept {
    /* Packs the 4-byte fixed ticker into a hash value. */
    return (static_cast<std::size_t>(ticker[0]) << 24U) |
           (static_cast<std::size_t>(ticker[1]) << 16U) |
           (static_cast<std::size_t>(ticker[2]) << 8U) |
           static_cast<std::size_t>(ticker[3]);
}

bool SymbolTable::registerSymbol(matching_core::SymbolId symbol_id,
                                 std::string_view ticker) {
    /* Registers a unique non-zero SymbolId <-> ticker mapping; returns false on conflict. */
    if (symbol_id == 0) {
        return false;
    }
    const auto ticker_bytes = toTickerBytes(ticker);
    if (!ticker_bytes.has_value()) {
        return false;
    }
    if (ticker_to_id_.contains(*ticker_bytes) ||
        id_to_ticker_.contains(symbol_id)) {
        return false;
    }
    ticker_to_id_.emplace(*ticker_bytes, symbol_id);
    id_to_ticker_.emplace(symbol_id, *ticker_bytes);
    symbol_ids_.push_back(symbol_id);
    return true;
}

std::optional<matching_core::SymbolId> SymbolTable::findSymbolId(
    const protocol::TickerBytes& ticker) const {
    /* Returns the SymbolId registered for ticker, or empty if unknown. */
    const auto it = ticker_to_id_.find(ticker);
    if (it == ticker_to_id_.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::optional<protocol::TickerBytes> SymbolTable::findTicker(
    matching_core::SymbolId symbol_id) const {
    /* Returns the 4-byte ticker registered for symbol_id, or empty if unknown. */
    const auto it = id_to_ticker_.find(symbol_id);
    if (it == id_to_ticker_.end()) {
        return std::nullopt;
    }
    return it->second;
}

const std::vector<matching_core::SymbolId>& SymbolTable::symbolIds() const {
    /* Returns all registered SymbolIds in registration order. */
    return symbol_ids_;
}

}  // namespace stock_exchange::app

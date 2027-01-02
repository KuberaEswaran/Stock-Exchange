#pragma once

#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <stock_exchange/matching_core/domain_types.hpp>
#include <stock_exchange/protocol/messages.hpp>

namespace stock_exchange::app {

// Maps wire ticker bytes (1-4 uppercase ASCII chars, NUL-padded) to SymbolId.
// SymbolId 0 is reserved as "unknown" so rejected Add/Modify commands still journal.
class SymbolTable {
public:
    bool registerSymbol(matching_core::SymbolId symbol_id,
                        std::string_view ticker);

    std::optional<matching_core::SymbolId> findSymbolId(
        const protocol::TickerBytes& ticker) const;
    std::optional<protocol::TickerBytes> findTicker(
        matching_core::SymbolId symbol_id) const;

    const std::vector<matching_core::SymbolId>& symbolIds() const;

private:
    struct TickerHash {
        std::size_t operator()(const protocol::TickerBytes& ticker) const noexcept;
    };

    std::unordered_map<protocol::TickerBytes, matching_core::SymbolId, TickerHash>
        ticker_to_id_;
    std::unordered_map<matching_core::SymbolId, protocol::TickerBytes>
        id_to_ticker_;
    std::vector<matching_core::SymbolId> symbol_ids_;
};

}  // namespace stock_exchange::app

#pragma once

#include <cstddef>
#include <expected>
#include <unordered_map>
#include <unordered_set>

#include <stock_exchange/matching_core/order_book.hpp>

namespace stock_exchange::matching_core {

struct AddOrderCommand {
    TraderId trader_id{};
    ClientOrderId client_order_id{};
    SymbolId symbol{};
    Side side{};
    OrderType type{OrderType::limit};
    PriceTicks price{};
    Quantity quantity{};
    SeqNo sequence{};
};

enum class AddOrderError {
    duplicate_client_order_id,
    order_id_exhausted,
    order_id_collision,
};

class MatchingState {
private:
    friend class MatchingEngine;

    struct ActiveOrderLocation {
        SymbolId symbol{};
        TraderId trader_id{};
    };

    struct ClientOrderKey {
        TraderId trader_id{};
        ClientOrderId client_order_id{};

        bool operator==(const ClientOrderKey&) const = default;
    };

    struct ClientOrderKeyHash {
        std::size_t operator()(const ClientOrderKey& key) const noexcept;
    };

    std::unordered_set<ClientOrderKey, ClientOrderKeyHash> used_client_order_ids_;
    std::unordered_map<SymbolId, OrderBook> order_books_;
    std::unordered_map<OrderId, ActiveOrderLocation> active_orders_;
    OrderId next_order_id_{1};
};

class MatchingEngine {
public:
    static std::expected<OrderId, AddOrderError> addOrder(
        MatchingState& state, const AddOrderCommand& command);
    static bool removeOrder(MatchingState& state,
                            TraderId trader_id,
                            OrderId order_id);
};

}  // namespace stock_exchange::matching_core
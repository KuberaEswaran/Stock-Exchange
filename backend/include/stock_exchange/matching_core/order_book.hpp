#pragma once

#include <functional>
#include <list>
#include <map>
#include <optional>
#include <unordered_map>

#include <stock_exchange/matching_core/order.hpp>

namespace stock_exchange::matching_core {

// Copy of a waiting order and its remaining quantity.
struct RestingOrder {
    Order order{};
    Quantity remaining_quantity{};
};

// Price-first, arrival-sequence (FIFO) order book for one symbol.
class OrderBook {
public:
    bool addOrder(const Order& order);
    // Used when remaining quantity is less than original (e.g., partial fill).
    bool addOrder(const Order& order, Quantity remaining_quantity);
    bool removeOrder(OrderId order_id);
    // Highest buy or lowest sell; empty if that side has no waiting orders.
    std::optional<RestingOrder> bestOrder(Side side) const;
    std::optional<RestingOrder> findOrder(OrderId order_id) const;
    // Removes the order at zero; keeps queue position on partial fills.
    bool applyFill(OrderId order_id, Quantity fill_quantity);
    // Shrinks total and remaining quantities in place, keeping queue position.
    bool amendOrderQuantity(OrderId order_id,
                            Quantity new_total_quantity,
                            Quantity new_remaining_quantity);

private:
    struct OrderNode {
        Order order{};
        Quantity remaining_quantity{};
        OrderNode* previous{};
        OrderNode* next{};
    };

    struct PriceLevel {
        OrderNode* first_order{};
        OrderNode* last_order{};
    };

    using BidLevels =
        std::map<PriceTicks, PriceLevel, std::greater<PriceTicks>>;
    using AskLevels = std::map<PriceTicks, PriceLevel>;
    using OrderNodes = std::list<OrderNode>;

    void appendOrderToLevel(PriceLevel& price_level, OrderNode* new_order);
    bool unlinkOrderFromLevel(PriceLevel& price_level, OrderNode& order_node);

    BidLevels bid_levels;
    AskLevels ask_levels;
    OrderNodes order_nodes;
    std::unordered_map<OrderId, OrderNodes::iterator> order_lookup;
};

}  // namespace stock_exchange::matching_core
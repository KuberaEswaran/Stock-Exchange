#pragma once

#include <functional>
#include <list>
#include <map>
#include <unordered_map>

#include <stock_exchange/matching_core/order.hpp>

namespace stock_exchange::matching_core {

struct OrderNode {
    Order order{};
    OrderNode* previous{};
    OrderNode* next{};
};

struct PriceLevel {
    OrderNode* first_order{};
    OrderNode* last_order{};
};

class OrderBook {
public:
    bool addOrder(const Order& order);
    bool removeOrder(OrderId order_id);

private:
    using BidLevels =
        std::map<PriceTicks, PriceLevel, std::greater<PriceTicks>>;
    using AskLevels = std::map<PriceTicks, PriceLevel>;
    using OrderNodes = std::list<OrderNode>;

    BidLevels bid_levels;
    AskLevels ask_levels;
    OrderNodes order_nodes;
    std::unordered_map<OrderId, OrderNodes::iterator> order_lookup;
};

}  // namespace stock_exchange::matching_core
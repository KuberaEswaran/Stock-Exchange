#pragma once

#include <functional>
#include <list>
#include <map>
#include <unordered_map>

#include <stock_exchange/matching_core/order.hpp>

namespace stock_exchange::matching_core {

struct OrderKey {
    SessionId session{};
    ClientOrderId client_order_id{};

    bool operator==(const OrderKey& other) const {
        return session == other.session &&
               client_order_id == other.client_order_id;
    }
};

struct OrderKeyHash {
    std::size_t operator()(const OrderKey& key) const noexcept {
        return std::hash<SessionId>{}(key.session) ^
               (std::hash<ClientOrderId>{}(key.client_order_id) << 1);
    }
};

struct OrderNode {
    Order order{};
    OrderNode* previous{};
    OrderNode* next{};
};

struct PriceLevel {
    OrderNode* first_order{};
    OrderNode* last_order{};
};

enum class AddOrderResult {
    added,
    duplicate_order,
};

class OrderBook {
public:
    AddOrderResult addOrder(const Order& order);

private:
    using BidLevels =
        std::map<PriceTicks, PriceLevel, std::greater<PriceTicks>>;
    using AskLevels = std::map<PriceTicks, PriceLevel>;

    BidLevels bid_levels;
    AskLevels ask_levels;
    std::list<OrderNode> order_nodes;
    std::unordered_map<OrderKey, OrderNode*, OrderKeyHash> order_lookup;
};

}  // namespace stock_exchange::matching_core
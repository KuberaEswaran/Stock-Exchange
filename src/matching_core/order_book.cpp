#include <stock_exchange/matching_core/order_book.hpp>

namespace stock_exchange::matching_core {

AddOrderResult OrderBook::addOrder(const Order& order) {
    const OrderKey order_key{order.session, order.client_order_id};
    if (order_lookup.contains(order_key)) {
        return AddOrderResult::duplicate_order;
    }

    order_nodes.push_back(OrderNode{order});
    OrderNode* new_order = &order_nodes.back();

    if (order.side == Side::buy) {
        PriceLevel& price_level = bid_levels[order.price];

        if (price_level.last_order == nullptr) {
            price_level.first_order = new_order;
        } else {
            price_level.last_order->next = new_order;
            new_order->previous = price_level.last_order;
        }

        price_level.last_order = new_order;
    } else {
        PriceLevel& price_level = ask_levels[order.price];

        if (price_level.last_order == nullptr) {
            price_level.first_order = new_order;
        } else {
            price_level.last_order->next = new_order;
            new_order->previous = price_level.last_order;
        }

        price_level.last_order = new_order;
    }

    order_lookup.emplace(order_key, new_order);
    return AddOrderResult::added;
}

}  // namespace stock_exchange::matching_core
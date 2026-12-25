#include <stock_exchange/matching_core/order_book.hpp>

#include <iterator>

namespace stock_exchange::matching_core {

bool OrderBook::addOrder(const Order& order) {
    if (order_lookup.contains(order.order_id)) {
        return false;
    }

    order_nodes.push_back(OrderNode{.order = order});
    const auto order_iterator = std::prev(order_nodes.end());
    OrderNode* new_order = &*order_iterator;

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

    order_lookup.emplace(order.order_id, order_iterator);
    return true;
}

bool OrderBook::removeOrder(OrderId order_id) {
    const auto order_iterator = order_lookup.find(order_id);
    if (order_iterator == order_lookup.end()) {
        return false;
    }

    OrderNode& order_node = *order_iterator->second;
    if (order_node.order.side == Side::buy) {
        const auto level_iterator = bid_levels.find(order_node.order.price);
        if (level_iterator == bid_levels.end()) {
            return false;
        }

        PriceLevel& price_level = level_iterator->second;
        if (order_node.previous == nullptr) {
            price_level.first_order = order_node.next;
        } else {
            order_node.previous->next = order_node.next;
        }
        if (order_node.next == nullptr) {
            price_level.last_order = order_node.previous;
        } else {
            order_node.next->previous = order_node.previous;
        }
        if (price_level.first_order == nullptr) {
            bid_levels.erase(level_iterator);
        }
    } else {
        const auto level_iterator = ask_levels.find(order_node.order.price);
        if (level_iterator == ask_levels.end()) {
            return false;
        }

        PriceLevel& price_level = level_iterator->second;
        if (order_node.previous == nullptr) {
            price_level.first_order = order_node.next;
        } else {
            order_node.previous->next = order_node.next;
        }
        if (order_node.next == nullptr) {
            price_level.last_order = order_node.previous;
        } else {
            order_node.next->previous = order_node.previous;
        }
        if (price_level.first_order == nullptr) {
            ask_levels.erase(level_iterator);
        }
    }

    order_nodes.erase(order_iterator->second);
    order_lookup.erase(order_iterator);
    return true;
}

}  // namespace stock_exchange::matching_core
#include <stock_exchange/matching_core/order_book.hpp>

#include <iterator>

namespace stock_exchange::matching_core {
namespace {

bool hasValidQuantities(const Order& order, Quantity remaining_quantity) {
    /* Checks that original and remaining quantities are positive and consistent. */
    return order.quantity > 0 && remaining_quantity > 0 &&
           remaining_quantity <= order.quantity;
}

}  // namespace

void OrderBook::appendOrderToLevel(PriceLevel& price_level,
                                   OrderNode* new_order) {
    /* Appends an order node to the back of its price level (FIFO). */
    if (price_level.last_order == nullptr) {
        price_level.first_order = new_order;
    } else {
        price_level.last_order->next = new_order;
        new_order->previous = price_level.last_order;
    }
    price_level.last_order = new_order;
}

bool OrderBook::unlinkOrderFromLevel(PriceLevel& price_level,
                                     OrderNode& order_node) {
    /* Unlinks an order node and returns true if the level is now empty. */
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
    return price_level.first_order == nullptr;
}

bool OrderBook::addOrder(const Order& order) {
    /* Adds a new order with its full quantity still waiting. */
    return addOrder(order, order.quantity);
}

bool OrderBook::addOrder(const Order& order, Quantity remaining_quantity) {
    /* Validates and inserts a waiting order into the book with its leftover quantity.
     * Preserves the original order quantity and appends at the back of its price level. */

    // 1. Validate quantities and ensure the order ID is not already active
    if (!hasValidQuantities(order, remaining_quantity) ||
        order_lookup.contains(order.order_id)) {
        return false;
    }

    // 2. Store the node preserving both original and remaining quantity
    order_nodes.push_back(OrderNode{
        .order = order,
        .remaining_quantity = remaining_quantity,
    });
    const auto order_iterator = std::prev(order_nodes.end());
    OrderNode* new_order = &*order_iterator;

    // 3. Append the node to the back of its buy or sell price level (FIFO)
    if (order.side == Side::buy) {
        appendOrderToLevel(bid_levels[order.price], new_order);
    } else {
        appendOrderToLevel(ask_levels[order.price], new_order);
    }

    // 4. Index by OrderId for constant-time lookup on remove and trade updates
    order_lookup.emplace(order.order_id, order_iterator);
    return true;
}

bool OrderBook::removeOrder(OrderId order_id) {
    /* Removes a waiting order from its price level and deletes its storage.
     * Returns false if the order ID is not currently waiting in this book. */

    // 1. Find the order in the lookup table
    const auto order_iterator = order_lookup.find(order_id);
    if (order_iterator == order_lookup.end()) {
        return false;
    }

    // 2. Unlink the node from its price level and erase the level if empty
    OrderNode& order_node = *order_iterator->second;
    if (order_node.order.side == Side::buy) {
        const auto level_iterator = bid_levels.find(order_node.order.price);
        if (level_iterator == bid_levels.end()) {
            return false;
        }
        if (unlinkOrderFromLevel(level_iterator->second, order_node)) {
            bid_levels.erase(level_iterator);
        }
    } else {
        const auto level_iterator = ask_levels.find(order_node.order.price);
        if (level_iterator == ask_levels.end()) {
            return false;
        }
        if (unlinkOrderFromLevel(level_iterator->second, order_node)) {
            ask_levels.erase(level_iterator);
        }
    }

    // 3. Erase the node storage and lookup entry
    order_nodes.erase(order_iterator->second);
    order_lookup.erase(order_iterator);
    return true;
}

std::optional<RestingOrder> OrderBook::bestOrder(Side side) const {
    /* Finds the front waiting order at the best price level for the given side.
     * Returns a value copy, or empty if no orders are waiting on that side. */

    // 1. Pick the front node from the highest buy or lowest sell level
    const OrderNode* node = nullptr;
    if (side == Side::buy) {
        if (bid_levels.empty()) {
            return std::nullopt;
        }
        node = bid_levels.begin()->second.first_order;
    } else {
        if (ask_levels.empty()) {
            return std::nullopt;
        }
        node = ask_levels.begin()->second.first_order;
    }

    if (node == nullptr) {
        return std::nullopt;
    }

    // 2. Return a value copy so callers cannot modify internal book links
    return RestingOrder{
        .order = node->order,
        .remaining_quantity = node->remaining_quantity,
    };
}

bool OrderBook::reduceRemainingQuantity(OrderId order_id,
                                        Quantity traded_quantity) {
    /* Subtracts a traded quantity from a waiting order's remaining quantity.
     * Removes the order if it reaches zero; otherwise keeps its queue position. */

    // 1. Find the active order in this book
    const auto order_iterator = order_lookup.find(order_id);
    if (order_iterator == order_lookup.end()) {
        return false;
    }

    // 2. Reject zero trades and amounts larger than what remains
    OrderNode& order_node = *order_iterator->second;
    if (traded_quantity == 0 ||
        traded_quantity > order_node.remaining_quantity) {
        return false;
    }

    // 3. Subtract the traded amount and remove the order if completely filled
    order_node.remaining_quantity -= traded_quantity;
    if (order_node.remaining_quantity == 0) {
        return removeOrder(order_id);
    }

    return true;
}

}  // namespace stock_exchange::matching_core
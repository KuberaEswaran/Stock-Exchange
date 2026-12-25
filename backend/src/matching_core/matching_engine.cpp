#include <stock_exchange/matching_core/matching_engine.hpp>

#include <functional>
#include <limits>

namespace stock_exchange::matching_core {

std::size_t MatchingState::ClientOrderKeyHash::operator()(
    const ClientOrderKey& key) const noexcept {
    return std::hash<TraderId>{}(key.trader_id) ^
           (std::hash<ClientOrderId>{}(key.client_order_id) << 1U);
}

std::expected<OrderId, AddOrderError> MatchingEngine::addOrder(
    MatchingState& state, const AddOrderCommand& command) {
    const MatchingState::ClientOrderKey client_order_key{
        .trader_id = command.trader_id,
        .client_order_id = command.client_order_id,
    };
    if (state.used_client_order_ids_.contains(client_order_key)) {
        return std::unexpected(AddOrderError::duplicate_client_order_id);
    }
    if (state.next_order_id_ == 0) {
        return std::unexpected(AddOrderError::order_id_exhausted);
    }

    const OrderId order_id = state.next_order_id_;
    Order order{
        .symbol = command.symbol,
        .trader_id = command.trader_id,
        .order_id = order_id,
        .client_order_id = command.client_order_id,
        .side = command.side,
        .type = command.type,
        .price = command.price,
        .quantity = command.quantity,
        .sequence = command.sequence,
    };

    OrderBook& order_book = state.order_books_[command.symbol];
    if (!order_book.addOrder(order)) {
        return std::unexpected(AddOrderError::order_id_collision);
    }

    state.used_client_order_ids_.insert(client_order_key);
    state.active_orders_.emplace(
        order_id,
        MatchingState::ActiveOrderLocation{command.symbol, command.trader_id});
    state.next_order_id_ =
        order_id == std::numeric_limits<OrderId>::max() ? 0 : order_id + 1;
    return order_id;
}

bool MatchingEngine::removeOrder(MatchingState& state,
                                 TraderId trader_id,
                                 OrderId order_id) {
    const auto active_order = state.active_orders_.find(order_id);
    if (active_order == state.active_orders_.end() ||
        active_order->second.trader_id != trader_id) {
        return false;
    }

    const auto order_book =
        state.order_books_.find(active_order->second.symbol);
    if (order_book == state.order_books_.end() ||
        !order_book->second.removeOrder(order_id)) {
        return false;
    }

    state.active_orders_.erase(active_order);
    return true;
}

}  // namespace stock_exchange::matching_core
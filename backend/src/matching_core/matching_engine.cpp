#include <stock_exchange/matching_core/matching_engine.hpp>

#include <algorithm>
#include <functional>
#include <limits>

namespace stock_exchange::matching_core {
namespace {

Side oppositeSide(Side side) {
    /* Returns the opposite side (buy -> sell, sell -> buy). */
    return side == Side::buy ? Side::sell : Side::buy;
}

bool pricesCross(Side incoming_side,
                 PriceTicks incoming_price,
                 PriceTicks waiting_price) {
    /* Checks whether an incoming price can match a waiting order's price. */
    return incoming_side == Side::buy ? incoming_price >= waiting_price
                                      : incoming_price <= waiting_price;
}

TradeEvent makeTradeEvent(const AddOrderCommand& command,
                          OrderId incoming_order_id,
                          const RestingOrder& waiting_order,
                          Quantity traded_quantity,
                          SeqNo sequence,
                          Timestamp timestamp) {
    /* Creates a trade report containing both the buyer and seller details.
     * The trade always uses the waiting order's price, not the incoming price. */
    const bool incoming_is_buy = command.side == Side::buy;
    return TradeEvent{
        .symbol = command.symbol,
        .buyer_trader_id =
            incoming_is_buy ? command.trader_id : waiting_order.order.trader_id,
        .buyer_order_id =
            incoming_is_buy ? incoming_order_id : waiting_order.order.order_id,
        .seller_trader_id =
            incoming_is_buy ? waiting_order.order.trader_id : command.trader_id,
        .seller_order_id =
            incoming_is_buy ? waiting_order.order.order_id : incoming_order_id,
        .price = waiting_order.order.price,
        .quantity = traded_quantity,
        .sequence = sequence,
        .timestamp = timestamp,
    };
}

}  // namespace

std::size_t MatchingState::ClientOrderKeyHash::operator()(
    const ClientOrderKey& key) const noexcept {
    /* Builds a hash value from (trader_id, client_order_id). */
    return std::hash<TraderId>{}(key.trader_id) ^
           (std::hash<ClientOrderId>{}(key.client_order_id) << 1U);
}

bool MatchingState::addSymbol(SymbolId symbol) {
    /* Registers a stock symbol; returns false if already registered. */
    return symbols_.insert(symbol).second;
}

std::optional<RestingOrder> MatchingState::bestOrder(SymbolId symbol,
                                                     Side side) const {
    /* Returns the best waiting order for a symbol, or empty if none exist. */
    const auto it = order_books_.find(symbol);
    if (it == order_books_.end()) {
        return std::nullopt;
    }
    return it->second.bestOrder(side);
}

std::optional<AddOrderError> MatchingEngine::validateAddOrder(
    const MatchingState& state, const AddOrderCommand& command) {
    /* Checks all business rules for a new order without changing any state.
     * Returns the first rule violation found, or empty if the order is valid. */

    // 1. Symbol must be registered
    if (!state.symbols_.contains(command.symbol)) {
        return AddOrderError::unknown_symbol;
    }
    // 2. Only limit orders are supported for now
    if (command.type != OrderType::limit) {
        return AddOrderError::unsupported_order_type;
    }
    // 3. Price must be greater than zero
    if (command.price <= 0) {
        return AddOrderError::invalid_price;
    }
    // 4. Quantity must be greater than zero
    if (command.quantity == 0) {
        return AddOrderError::invalid_quantity;
    }
    // 5. Same trader cannot reuse a client order ID
    const MatchingState::ClientOrderKey client_order_key{
        .trader_id = command.trader_id,
        .client_order_id = command.client_order_id,
    };
    if (state.used_client_order_ids_.contains(client_order_key)) {
        return AddOrderError::duplicate_client_order_id;
    }
    // 6. Engine must still have an unused order ID left
    if (state.next_order_id_ == 0) {
        return AddOrderError::order_id_exhausted;
    }

    return std::nullopt;
}

OrderId MatchingEngine::allocateOrderId(MatchingState& state) {
    /* Returns the next order ID and advances the counter (0 when exhausted). */
    const OrderId order_id = state.next_order_id_;
    state.next_order_id_ =
        order_id == std::numeric_limits<OrderId>::max() ? 0 : order_id + 1;
    return order_id;
}

std::optional<TradeEvent> MatchingEngine::executeTrade(
    MatchingState& state,
    OrderBook& order_book,
    const RestingOrder& waiting_order,
    const AddOrderCommand& command,
    OrderId incoming_order_id,
    Quantity traded_quantity,
    SeqNo sequence,
    Timestamp timestamp) {
    /* Runs one trade between the incoming order and one waiting order in the book.
     * Subtracts the traded quantity, cleans up if finished, and returns the TradeEvent. */

    // 1. Subtract the traded quantity from the waiting order (removes it if it hits 0)
    const bool waiting_order_completed =
        traded_quantity == waiting_order.remaining_quantity;
    if (!order_book.reduceRemainingQuantity(waiting_order.order.order_id,
                                            traded_quantity)) {
        return std::nullopt;
    }

    // 2. Remove the owner record if the waiting order has no quantity left
    if (waiting_order_completed) {
        state.active_orders_.erase(waiting_order.order.order_id);
    }

    // 3. Build the trade report for both the buyer and the seller
    return makeTradeEvent(command, incoming_order_id, waiting_order,
                          traded_quantity, sequence, timestamp);
}

Quantity MatchingEngine::matchAgainstBook(MatchingState& state,
                                          OrderBook& order_book,
                                          const AddOrderCommand& command,
                                          OrderId incoming_order_id,
                                          SeqNo sequence,
                                          Timestamp timestamp,
                                          std::vector<TradeEvent>& trades) {
    /* Matches the incoming order against opposite-side waiting orders until done.
     * Saves every trade created and returns how much incoming quantity is still left. */
    const Side waiting_side = oppositeSide(command.side);
    Quantity remaining_quantity = command.quantity;

    // Keep matching the best waiting order while prices agree and quantity remains
    while (remaining_quantity > 0) {
        const auto best_waiting = order_book.bestOrder(waiting_side);
        if (!best_waiting.has_value() ||
            !pricesCross(command.side, command.price,
                         best_waiting->order.price)) {
            break;
        }

        // Trade whichever side has less quantity left
        const Quantity traded_quantity =
            std::min(remaining_quantity, best_waiting->remaining_quantity);
        const auto trade = executeTrade(state, order_book, *best_waiting,
                                        command, incoming_order_id,
                                        traded_quantity, sequence, timestamp);
        if (!trade.has_value()) {
            break;
        }

        trades.push_back(*trade);
        remaining_quantity -= traded_quantity;
    }

    return remaining_quantity;
}

bool MatchingEngine::restRemainingOrder(MatchingState& state,
                                        OrderBook& order_book,
                                        const AddOrderCommand& command,
                                        OrderId order_id,
                                        Quantity remaining_quantity,
                                        SeqNo sequence) {
    /* Places the unmatched leftover quantity of an incoming order into the book.
     * Keeps the original order quantity and saves the owner so it can be cancelled later. */
    Order order{
        .symbol = command.symbol,
        .trader_id = command.trader_id,
        .order_id = order_id,
        .client_order_id = command.client_order_id,
        .side = command.side,
        .type = command.type,
        .price = command.price,
        .quantity = command.quantity,
        .sequence = sequence,
    };

    if (!order_book.addOrder(order, remaining_quantity)) {
        return false;
    }

    state.active_orders_.emplace(
        order_id,
        MatchingState::ActiveOrderLocation{command.symbol, command.trader_id});
    return true;
}

AcceptedEvent MatchingEngine::recordAcceptedOrder(
    MatchingState& state,
    const AddOrderCommand& command,
    OrderId order_id,
    SeqNo sequence,
    Timestamp timestamp) {
    /* Marks the trader's client order ID as permanently used after acceptance.
     * Returns the AcceptedEvent to send back to the caller. */

    // Saved even if the order traded completely and never stayed in the book
    state.used_client_order_ids_.insert(MatchingState::ClientOrderKey{
        .trader_id = command.trader_id,
        .client_order_id = command.client_order_id,
    });

    return AcceptedEvent{
        .order_id = order_id,
        .trader_id = command.trader_id,
        .client_order_id = command.client_order_id,
        .symbol = command.symbol,
        .sequence = sequence,
        .timestamp = timestamp,
    };
}

AddOrderResult MatchingEngine::addOrder(MatchingState& state,
                                        const AddOrderCommand& command,
                                        SeqNo sequence,
                                        Timestamp timestamp) {
    /* Validates one incoming order, matches any crossing orders, and saves leftovers.
     * Returns Accepted (with any trades created) or Rejected if a rule fails. */

    // 1. Validate business rules before changing any state
    if (const auto error = validateAddOrder(state, command)) {
        return AddOrderResult{
            .outcome = RejectedEvent{
                .trader_id = command.trader_id,
                .client_order_id = command.client_order_id,
                .reason = *error,
                .sequence = sequence,
                .timestamp = timestamp,
            },
            .trades = {},
        };
    }

    // 2. Assign the next engine-generated order ID
    const OrderId order_id = allocateOrderId(state);

    // 3. Match against waiting orders on the opposite side
    OrderBook& order_book = state.order_books_[command.symbol];
    std::vector<TradeEvent> trades;
    const Quantity remaining_quantity = matchAgainstBook(
        state, order_book, command, order_id, sequence, timestamp, trades);

    // 4. Add any unmatched leftover quantity to the order book
    if (remaining_quantity > 0 &&
        !restRemainingOrder(state, order_book, command, order_id,
                            remaining_quantity, sequence)) {
        return AddOrderResult{
            .outcome = RejectedEvent{
                .trader_id = command.trader_id,
                .client_order_id = command.client_order_id,
                .reason = AddOrderError::order_id_collision,
                .sequence = sequence,
                .timestamp = timestamp,
            },
            .trades = std::move(trades),
        };
    }

    // 5. Mark the client order ID as used and return Accepted + trades
    return AddOrderResult{
        .outcome = recordAcceptedOrder(state, command, order_id, sequence,
                                       timestamp),
        .trades = std::move(trades),
    };
}

bool MatchingEngine::removeOrder(MatchingState& state,
                                 TraderId trader_id,
                                 OrderId order_id) {
    /* Removes an open order only if it belongs to the given trader.
     * Returns false if the order is missing or owned by someone else. */

    // 1. Check that the order exists and belongs to this trader
    //    (SessionId is for routing replies only, not ownership)
    const auto active_order = state.active_orders_.find(order_id);
    if (active_order == state.active_orders_.end() ||
        active_order->second.trader_id != trader_id) {
        return false;
    }

    // 2. Find the symbol's book and remove the waiting order
    const auto order_book =
        state.order_books_.find(active_order->second.symbol);
    if (order_book == state.order_books_.end() ||
        !order_book->second.removeOrder(order_id)) {
        return false;
    }

    // 3. Remove the owner record; the client order ID stays reserved
    state.active_orders_.erase(active_order);
    return true;
}

}  // namespace stock_exchange::matching_core
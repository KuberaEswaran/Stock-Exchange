#include <stock_exchange/matching_core/matching_engine.hpp>

#include <algorithm>
#include <functional>
#include <limits>
#include <utility>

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

ModifiedEvent makeModifiedEvent(const OrderRecord& record,
                                SeqNo sequence,
                                Timestamp timestamp) {
    /* Builds a ModifiedEvent from the updated order record. */
    return ModifiedEvent{
        .order_id = record.order_id,
        .trader_id = record.trader_id,
        .client_order_id = record.client_order_id,
        .symbol = record.symbol,
        .new_price = record.price,
        .new_total_quantity = record.total_quantity,
        .open_quantity = record.open_quantity,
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

std::optional<OrderRecord> MatchingState::orderRecord(OrderId order_id) const {
    /* Looks up an accepted order's ledger record, even after fill or cancel. */
    const auto it = order_records_.find(order_id);
    if (it == order_records_.end()) {
        return std::nullopt;
    }
    return it->second;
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

std::optional<MatchingEngine::OpenOrderCheckError>
MatchingEngine::checkOpenOrderAccess(const MatchingState& state,
                                     TraderId trader_id,
                                     OrderId order_id) {
    /* Checks existence, ownership, and open status shared by cancel and modify.
     * Ownership runs before status so non-owners cannot inspect order state. */

    // 1. Order must exist in the ledger
    const auto record_it = state.order_records_.find(order_id);
    if (record_it == state.order_records_.end()) {
        return OpenOrderCheckError::order_not_found;
    }
    // 2. Only the owning trader may touch the order
    if (record_it->second.trader_id != trader_id) {
        return OpenOrderCheckError::wrong_owner;
    }
    // 3. Closed (filled or cancelled) orders cannot be modified or cancelled
    if (record_it->second.status != OrderStatus::open) {
        return OpenOrderCheckError::order_not_open;
    }

    return std::nullopt;
}

std::optional<CancelOrderError> MatchingEngine::validateCancelOrder(
    const MatchingState& state, const CancelOrderCommand& command) {
    /* Maps the shared open-order access check into a CancelOrderError. */
    const auto error =
        checkOpenOrderAccess(state, command.trader_id, command.order_id);
    if (!error.has_value()) {
        return std::nullopt;
    }
    if (*error == OpenOrderCheckError::order_not_found) {
        return CancelOrderError::order_not_found;
    }
    if (*error == OpenOrderCheckError::wrong_owner) {
        return CancelOrderError::wrong_owner;
    }
    return CancelOrderError::order_not_open;
}

std::optional<ModifyOrderError> MatchingEngine::validateModifyOrder(
    const MatchingState& state, const ModifyOrderCommand& command) {
    /* Checks open-order access, immutable fields, and new price/quantity rules.
     * Rejects new total quantities that are not strictly greater than filled. */

    // 1. Reuse shared existence, ownership, and open-status checks
    if (const auto error =
            checkOpenOrderAccess(state, command.trader_id, command.order_id)) {
        if (*error == OpenOrderCheckError::order_not_found) {
            return ModifyOrderError::order_not_found;
        }
        if (*error == OpenOrderCheckError::wrong_owner) {
            return ModifyOrderError::wrong_owner;
        }
        return ModifyOrderError::order_not_open;
    }

    // 2. Symbol and side cannot change on modify
    const OrderRecord& record = state.order_records_.at(command.order_id);
    if (command.symbol != record.symbol) {
        return ModifyOrderError::cannot_change_symbol;
    }
    if (command.side != record.side) {
        return ModifyOrderError::cannot_change_side;
    }

    // 3. New price must be positive and new total must exceed filled quantity
    if (command.new_price <= 0) {
        return ModifyOrderError::invalid_price;
    }
    if (command.new_total_quantity <= record.filled_quantity) {
        return ModifyOrderError::invalid_quantity;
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
    const IncomingOrder& incoming_order,
    Quantity traded_quantity,
    SeqNo sequence,
    Timestamp timestamp) {
    /* Runs one trade between an incoming order and a waiting order in the book.
     * Updates remaining/filled ledger counts, cleans up if done, and builds TradeEvent. */

    // 1. Subtract the traded quantity from the waiting order (removes it if it hits 0)
    const bool waiting_order_completed =
        traded_quantity == waiting_order.remaining_quantity;
    if (!order_book.applyFill(waiting_order.order.order_id,
                              traded_quantity)) {
        return std::nullopt;
    }

    // 2. Update the waiting order's ledger record and remove owner if completed
    const auto waiting_record_it =
        state.order_records_.find(waiting_order.order.order_id);
    if (waiting_record_it != state.order_records_.end()) {
        waiting_record_it->second.filled_quantity += traded_quantity;
        waiting_record_it->second.open_quantity -= traded_quantity;
        if (waiting_order_completed) {
            waiting_record_it->second.status = OrderStatus::filled;
        }
    }
    if (waiting_order_completed) {
        state.active_orders_.erase(waiting_order.order.order_id);
    }

    // 3. Build the trade report using the waiting order's price
    const bool incoming_is_buy = incoming_order.side == Side::buy;
    return TradeEvent{
        .symbol = incoming_order.symbol,
        .buyer_trader_id = incoming_is_buy ? incoming_order.trader_id
                                           : waiting_order.order.trader_id,
        .buyer_order_id = incoming_is_buy ? incoming_order.order_id
                                          : waiting_order.order.order_id,
        .seller_trader_id = incoming_is_buy ? waiting_order.order.trader_id
                                            : incoming_order.trader_id,
        .seller_order_id = incoming_is_buy ? waiting_order.order.order_id
                                           : incoming_order.order_id,
        .price = waiting_order.order.price,
        .quantity = traded_quantity,
        .sequence = sequence,
        .timestamp = timestamp,
    };
}

Quantity MatchingEngine::matchAgainstBook(MatchingState& state,
                                          OrderBook& order_book,
                                          const IncomingOrder& incoming_order,
                                          SeqNo sequence,
                                          Timestamp timestamp,
                                          std::vector<TradeEvent>& trades) {
    /* Matches an incoming order against opposite-side waiting orders until done.
     * Saves every trade created and returns how much incoming quantity is still left. */
    const Side waiting_side = oppositeSide(incoming_order.side);
    Quantity remaining_quantity = incoming_order.quantity;

    while (remaining_quantity > 0) {
        const auto best_waiting = order_book.bestOrder(waiting_side);
        if (!best_waiting.has_value() ||
            !pricesCross(incoming_order.side, incoming_order.price,
                         best_waiting->order.price)) {
            break;
        }

        // Trade whichever side has less quantity left
        const Quantity traded_quantity =
            std::min(remaining_quantity, best_waiting->remaining_quantity);
        const auto trade =
            executeTrade(state, order_book, *best_waiting, incoming_order,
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
                                        const Order& order,
                                        Quantity remaining_quantity) {
    /* Places the unmatched leftover quantity of an order into the book.
     * Keeps the original total quantity and records the owner for cancel/modify. */
    if (!order_book.addOrder(order, remaining_quantity)) {
        return false;
    }

    state.active_orders_.emplace(
        order.order_id,
        MatchingState::ActiveOrderLocation{order.symbol, order.trader_id});
    return true;
}

AcceptedEvent MatchingEngine::recordAcceptedOrder(
    MatchingState& state,
    const AddOrderCommand& command,
    OrderId order_id,
    Quantity remaining_quantity,
    SeqNo sequence,
    Timestamp timestamp) {
    /* Reserves the trader's client order ID and records the order's ledger entry.
     * Keeps IDs reserved even when the order filled completely without resting. */

    // 1. Reserve (trader_id, client_order_id) permanently
    state.used_client_order_ids_.insert(MatchingState::ClientOrderKey{
        .trader_id = command.trader_id,
        .client_order_id = command.client_order_id,
    });

    // 2. Save the order record for ownership checks and quantity reconciliation
    state.order_records_.emplace(
        order_id,
        OrderRecord{
            .order_id = order_id,
            .trader_id = command.trader_id,
            .client_order_id = command.client_order_id,
            .symbol = command.symbol,
            .side = command.side,
            .price = command.price,
            .total_quantity = command.quantity,
            .filled_quantity = command.quantity - remaining_quantity,
            .open_quantity = remaining_quantity,
            .cancelled_quantity = 0,
            .status = remaining_quantity == 0 ? OrderStatus::filled
                                              : OrderStatus::open,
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
    const IncomingOrder incoming_order{
        .symbol = command.symbol,
        .trader_id = command.trader_id,
        .order_id = order_id,
        .side = command.side,
        .price = command.price,
        .quantity = command.quantity,
    };
    const Quantity remaining_quantity = matchAgainstBook(
        state, order_book, incoming_order, sequence, timestamp, trades);

    // 4. Add any unmatched leftover quantity to the order book
    if (remaining_quantity > 0) {
        const Order resting_order{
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
        if (!restRemainingOrder(state, order_book, resting_order,
                                remaining_quantity)) {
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
    }

    // 5. Reserve the client order ID, save the ledger record, and return Accepted
    return AddOrderResult{
        .outcome = recordAcceptedOrder(state, command, order_id,
                                       remaining_quantity, sequence, timestamp),
        .trades = std::move(trades),
    };
}

CancelOrderResult MatchingEngine::cancelOrder(MatchingState& state,
                                              const CancelOrderCommand& command,
                                              SeqNo sequence,
                                              Timestamp timestamp) {
    /* Validates ownership and status, removes the waiting order, and records cancelled qty.
     * Leaves the trader's client order ID permanently reserved. */

    // 1. Validate existence, ownership, and open status
    if (const auto error = validateCancelOrder(state, command)) {
        return CancelOrderResult{
            .outcome = CancelRejectedEvent{
                .trader_id = command.trader_id,
                .order_id = command.order_id,
                .reason = *error,
                .sequence = sequence,
                .timestamp = timestamp,
            },
        };
    }

    // 2. Remove the waiting order from its book and active owner map
    OrderRecord& record = state.order_records_.at(command.order_id);
    const auto order_book = state.order_books_.find(record.symbol);
    if (order_book == state.order_books_.end() ||
        !order_book->second.removeOrder(command.order_id)) {
        return CancelOrderResult{
            .outcome = CancelRejectedEvent{
                .trader_id = command.trader_id,
                .order_id = command.order_id,
                .reason = CancelOrderError::order_not_open,
                .sequence = sequence,
                .timestamp = timestamp,
            },
        };
    }
    state.active_orders_.erase(command.order_id);

    // 3. Move remaining open quantity to cancelled quantity in the ledger
    const Quantity cancelled_quantity = record.open_quantity;
    record.cancelled_quantity = cancelled_quantity;
    record.open_quantity = 0;
    record.status = OrderStatus::cancelled;

    return CancelOrderResult{
        .outcome = CancelledEvent{
            .order_id = record.order_id,
            .trader_id = record.trader_id,
            .client_order_id = record.client_order_id,
            .symbol = record.symbol,
            .cancelled_quantity = cancelled_quantity,
            .sequence = sequence,
            .timestamp = timestamp,
        },
    };
}

ModifyOrderResult MatchingEngine::modifyOrderInPlace(
    OrderBook& order_book,
    OrderRecord& record,
    const ModifyOrderCommand& command,
    Quantity new_open_quantity,
    SeqNo sequence,
    Timestamp timestamp) {
    /* Shrinks (or keeps) an order's quantity at the same price in place.
     * Preserves FIFO queue position and produces no trades. */
    if (!order_book.amendOrderQuantity(command.order_id,
                                       command.new_total_quantity,
                                       new_open_quantity)) {
        return ModifyOrderResult{
            .outcome = ModifyRejectedEvent{
                .trader_id = command.trader_id,
                .order_id = command.order_id,
                .reason = ModifyOrderError::order_not_open,
                .sequence = sequence,
                .timestamp = timestamp,
            },
            .trades = {},
        };
    }

    record.total_quantity = command.new_total_quantity;
    record.open_quantity = new_open_quantity;
    return ModifyOrderResult{
        .outcome = makeModifiedEvent(record, sequence, timestamp),
        .trades = {},
    };
}

ModifyOrderResult MatchingEngine::modifyOrderWithRequeue(
    MatchingState& state,
    OrderBook& order_book,
    OrderRecord& record,
    const ModifyOrderCommand& command,
    Quantity new_open_quantity,
    SeqNo sequence,
    Timestamp timestamp) {
    /* Removes the order to drop queue priority, matches if crossing, and re-rests leftovers.
     * Updates price, total/filled/open quantities, and marks filled if nothing remains. */

    // 1. Remove the old waiting order before matching so it loses priority
    if (!order_book.removeOrder(command.order_id)) {
        return ModifyOrderResult{
            .outcome = ModifyRejectedEvent{
                .trader_id = command.trader_id,
                .order_id = command.order_id,
                .reason = ModifyOrderError::order_not_open,
                .sequence = sequence,
                .timestamp = timestamp,
            },
            .trades = {},
        };
    }
    state.active_orders_.erase(command.order_id);

    // 2. Match the updated open quantity at the new price
    std::vector<TradeEvent> trades;
    const IncomingOrder incoming_order{
        .symbol = record.symbol,
        .trader_id = record.trader_id,
        .order_id = record.order_id,
        .side = record.side,
        .price = command.new_price,
        .quantity = new_open_quantity,
    };
    const Quantity remaining_quantity = matchAgainstBook(
        state, order_book, incoming_order, sequence, timestamp, trades);

    // 3. Re-insert any unmatched leftover at the back of the new price level
    if (remaining_quantity > 0) {
        const Order updated_order{
            .symbol = record.symbol,
            .trader_id = record.trader_id,
            .order_id = record.order_id,
            .client_order_id = record.client_order_id,
            .side = record.side,
            .type = OrderType::limit,
            .price = command.new_price,
            .quantity = command.new_total_quantity,
            .sequence = sequence,
        };
        if (!restRemainingOrder(state, order_book, updated_order,
                                remaining_quantity)) {
            return ModifyOrderResult{
                .outcome = ModifyRejectedEvent{
                    .trader_id = command.trader_id,
                    .order_id = command.order_id,
                    .reason = ModifyOrderError::order_id_collision,
                    .sequence = sequence,
                    .timestamp = timestamp,
                },
                .trades = std::move(trades),
            };
        }
    }

    // 4. Update the order ledger with the new price and reconciled quantities
    const Quantity traded_now = new_open_quantity - remaining_quantity;
    record.price = command.new_price;
    record.total_quantity = command.new_total_quantity;
    record.filled_quantity += traded_now;
    record.open_quantity = remaining_quantity;
    record.status =
        remaining_quantity == 0 ? OrderStatus::filled : OrderStatus::open;

    return ModifyOrderResult{
        .outcome = makeModifiedEvent(record, sequence, timestamp),
        .trades = std::move(trades),
    };
}

ModifyOrderResult MatchingEngine::modifyOrder(MatchingState& state,
                                              const ModifyOrderCommand& command,
                                              SeqNo sequence,
                                              Timestamp timestamp) {
    /* Validates a modify request and routes to in-place shrink or full requeue.
     * Same price without increasing quantity keeps priority; other changes lose it. */

    // 1. Validate ownership, open status, immutable fields, and new price/qty
    if (const auto error = validateModifyOrder(state, command)) {
        return ModifyOrderResult{
            .outcome = ModifyRejectedEvent{
                .trader_id = command.trader_id,
                .order_id = command.order_id,
                .reason = *error,
                .sequence = sequence,
                .timestamp = timestamp,
            },
            .trades = {},
        };
    }

    // 2. Look up the order record, its book, and the new open quantity
    OrderRecord& record = state.order_records_.at(command.order_id);
    const auto order_book_it = state.order_books_.find(record.symbol);
    if (order_book_it == state.order_books_.end()) {
        return ModifyOrderResult{
            .outcome = ModifyRejectedEvent{
                .trader_id = command.trader_id,
                .order_id = command.order_id,
                .reason = ModifyOrderError::order_not_open,
                .sequence = sequence,
                .timestamp = timestamp,
            },
            .trades = {},
        };
    }
    const Quantity new_open_quantity =
        command.new_total_quantity - record.filled_quantity;

    // 3. Preserve queue position only when price is unchanged and qty does not grow
    if (command.new_price == record.price &&
        command.new_total_quantity <= record.total_quantity) {
        return modifyOrderInPlace(order_book_it->second, record, command,
                                  new_open_quantity, sequence, timestamp);
    }

    return modifyOrderWithRequeue(state, order_book_it->second, record, command,
                                  new_open_quantity, sequence, timestamp);
}

}  // namespace stock_exchange::matching_core

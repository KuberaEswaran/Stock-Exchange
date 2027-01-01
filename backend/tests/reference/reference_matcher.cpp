#include "reference/reference_matcher.hpp"

#include <algorithm>
#include <functional>
#include <utility>

namespace stock_exchange::matching_core::reference {
namespace {

Side oppositeSide(Side side) {
    /* Returns the opposite side (buy -> sell, sell -> buy). */
    return side == Side::buy ? Side::sell : Side::buy;
}

bool pricesCross(Side incoming_side,
                 PriceTicks incoming_price,
                 PriceTicks resting_price) {
    /* Checks whether an incoming price can match a resting order's price. */
    return incoming_side == Side::buy ? incoming_price >= resting_price
                                      : incoming_price <= resting_price;
}

bool isBetterOrder(const RestingOrder& candidate,
                   const RestingOrder& current_best) {
    /* Compares two orders on the same side by price first, then sequence (FIFO). */
    if (candidate.order.price != current_best.order.price) {
        return candidate.order.side == Side::buy
                   ? candidate.order.price > current_best.order.price
                   : candidate.order.price < current_best.order.price;
    }
    return candidate.order.sequence < current_best.order.sequence;
}

ModifiedEvent makeModifiedEvent(const OrderRecord& record,
                                SeqNo sequence,
                                Timestamp timestamp) {
    /* Builds a ModifiedEvent from the updated reference order record. */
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

std::size_t ReferenceMatcher::ClientOrderKeyHash::operator()(
    const ClientOrderKey& key) const noexcept {
    /* Builds a hash value from (trader_id, client_order_id). */
    return std::hash<TraderId>{}(key.trader_id) ^
           (std::hash<ClientOrderId>{}(key.client_order_id) << 1U);
}

bool ReferenceMatcher::addSymbol(SymbolId symbol) {
    /* Registers a stock symbol; returns false if already registered. */
    return symbols_.insert(symbol).second;
}

std::optional<std::size_t> ReferenceMatcher::findBestOrderIndex(
    SymbolId symbol, Side side) const {
    /* Linearly scans open orders to find the highest-priority order for a side. */
    std::optional<std::size_t> best_index;
    for (std::size_t index = 0; index < open_orders_.size(); ++index) {
        const RestingOrder& candidate = open_orders_[index];
        if (candidate.order.symbol != symbol || candidate.order.side != side) {
            continue;
        }
        if (!best_index.has_value() ||
            isBetterOrder(candidate, open_orders_[*best_index])) {
            best_index = index;
        }
    }
    return best_index;
}

std::optional<std::size_t> ReferenceMatcher::findOpenOrderIndex(
    OrderId order_id) const {
    /* Linearly searches open orders for the given engine order ID. */
    for (std::size_t index = 0; index < open_orders_.size(); ++index) {
        if (open_orders_[index].order.order_id == order_id) {
            return index;
        }
    }
    return std::nullopt;
}

std::optional<RestingOrder> ReferenceMatcher::bestOrder(SymbolId symbol,
                                                        Side side) const {
    /* Returns the best resting order for a symbol and side, or empty if none. */
    const auto best_index = findBestOrderIndex(symbol, side);
    if (!best_index.has_value()) {
        return std::nullopt;
    }
    return open_orders_[*best_index];
}

std::optional<OrderRecord> ReferenceMatcher::orderRecord(
    OrderId order_id) const {
    /* Returns an accepted order's ledger record, even after fill or cancel. */
    const auto it = order_records_.find(order_id);
    if (it == order_records_.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::optional<ReferenceMatcher::OpenOrderCheckError>
ReferenceMatcher::checkOpenOrderAccess(TraderId trader_id,
                                       OrderId order_id) const {
    /* Checks existence, ownership, and open status shared by cancel and modify. */
    const auto record_it = order_records_.find(order_id);
    if (record_it == order_records_.end()) {
        return OpenOrderCheckError::order_not_found;
    }
    if (record_it->second.trader_id != trader_id) {
        return OpenOrderCheckError::wrong_owner;
    }
    if (record_it->second.status != OrderStatus::open) {
        return OpenOrderCheckError::order_not_open;
    }
    return std::nullopt;
}

std::optional<AddOrderError> ReferenceMatcher::validateAddOrder(
    const AddOrderCommand& command) const {
    /* Checks all business rules for a new order without changing state. */
    if (!symbols_.contains(command.symbol)) {
        return AddOrderError::unknown_symbol;
    }
    if (command.type != OrderType::limit) {
        return AddOrderError::unsupported_order_type;
    }
    if (command.price <= 0) {
        return AddOrderError::invalid_price;
    }
    if (command.quantity == 0) {
        return AddOrderError::invalid_quantity;
    }
    const ClientOrderKey key{
        .trader_id = command.trader_id,
        .client_order_id = command.client_order_id,
    };
    if (used_client_order_ids_.contains(key)) {
        return AddOrderError::duplicate_client_order_id;
    }
    if (next_order_id_ == 0) {
        return AddOrderError::order_id_exhausted;
    }
    return std::nullopt;
}

std::optional<CancelOrderError> ReferenceMatcher::validateCancelOrder(
    const CancelOrderCommand& command) const {
    /* Maps the shared open-order access check into a CancelOrderError. */
    const auto error = checkOpenOrderAccess(command.trader_id, command.order_id);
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

std::optional<ModifyOrderError> ReferenceMatcher::validateModifyOrder(
    const ModifyOrderCommand& command) const {
    /* Checks open-order access, immutable fields, and new price/quantity rules. */
    if (const auto error =
            checkOpenOrderAccess(command.trader_id, command.order_id)) {
        if (*error == OpenOrderCheckError::order_not_found) {
            return ModifyOrderError::order_not_found;
        }
        if (*error == OpenOrderCheckError::wrong_owner) {
            return ModifyOrderError::wrong_owner;
        }
        return ModifyOrderError::order_not_open;
    }

    const OrderRecord& record = order_records_.at(command.order_id);
    if (command.symbol != record.symbol) {
        return ModifyOrderError::cannot_change_symbol;
    }
    if (command.side != record.side) {
        return ModifyOrderError::cannot_change_side;
    }
    if (command.new_price <= 0) {
        return ModifyOrderError::invalid_price;
    }
    if (command.new_total_quantity <= record.filled_quantity) {
        return ModifyOrderError::invalid_quantity;
    }
    return std::nullopt;
}

OrderId ReferenceMatcher::allocateOrderId() {
    /* Returns the next order ID and advances the counter (0 when exhausted). */
    const OrderId order_id = next_order_id_;
    next_order_id_ =
        order_id == std::numeric_limits<OrderId>::max() ? 0 : order_id + 1;
    return order_id;
}

Quantity ReferenceMatcher::matchOrders(SymbolId symbol,
                                       TraderId trader_id,
                                       OrderId order_id,
                                       Side side,
                                       PriceTicks price,
                                       Quantity quantity,
                                       SeqNo sequence,
                                       Timestamp timestamp,
                                       std::vector<TradeEvent>& trades) {
    /* Repeatedly finds and trades against the best crossing resting order.
     * Updates resting ledger counts and returns the unmatched incoming quantity. */
    const Side resting_side = oppositeSide(side);
    Quantity remaining_quantity = quantity;

    while (remaining_quantity > 0) {
        // 1. Find the best opposite-side order and stop if prices do not cross
        const auto best_index = findBestOrderIndex(symbol, resting_side);
        if (!best_index.has_value()) {
            break;
        }
        RestingOrder& resting = open_orders_[*best_index];
        if (!pricesCross(side, price, resting.order.price)) {
            break;
        }

        // 2. Trade at the resting order's price and emit the TradeEvent
        const Quantity fill_quantity =
            std::min(remaining_quantity, resting.remaining_quantity);
        const bool incoming_is_buy = side == Side::buy;
        trades.push_back(TradeEvent{
            .symbol = symbol,
            .buyer_trader_id =
                incoming_is_buy ? trader_id : resting.order.trader_id,
            .buyer_order_id =
                incoming_is_buy ? order_id : resting.order.order_id,
            .seller_trader_id =
                incoming_is_buy ? resting.order.trader_id : trader_id,
            .seller_order_id =
                incoming_is_buy ? resting.order.order_id : order_id,
            .price = resting.order.price,
            .quantity = fill_quantity,
            .sequence = sequence,
            .timestamp = timestamp,
        });

        // 3. Update the resting order's ledger and remove it if completely filled
        OrderRecord& resting_record = order_records_.at(resting.order.order_id);
        resting_record.filled_quantity += fill_quantity;
        resting_record.open_quantity -= fill_quantity;
        resting.remaining_quantity -= fill_quantity;
        if (resting.remaining_quantity == 0) {
            resting_record.status = OrderStatus::filled;
            open_orders_.erase(open_orders_.begin() +
                               static_cast<std::ptrdiff_t>(*best_index));
        }

        remaining_quantity -= fill_quantity;
    }

    return remaining_quantity;
}

AddOrderResult ReferenceMatcher::addOrder(const AddOrderCommand& command,
                                          SeqNo sequence,
                                          Timestamp timestamp) {
    /* Validates, matches, and rests one incoming order using linear scans. */

    // 1. Validate business rules before mutating state
    if (const auto error = validateAddOrder(command)) {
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

    // 2. Allocate order ID and match against opposite-side resting orders
    const OrderId order_id = allocateOrderId();
    std::vector<TradeEvent> trades;
    const Quantity remaining_quantity =
        matchOrders(command.symbol, command.trader_id, order_id, command.side,
                    command.price, command.quantity, sequence, timestamp,
                    trades);

    // 3. Rest any leftover quantity with the original total quantity
    if (remaining_quantity > 0) {
        open_orders_.push_back(RestingOrder{
            .order = Order{
                .symbol = command.symbol,
                .trader_id = command.trader_id,
                .order_id = order_id,
                .client_order_id = command.client_order_id,
                .side = command.side,
                .type = command.type,
                .price = command.price,
                .quantity = command.quantity,
                .sequence = sequence,
            },
            .remaining_quantity = remaining_quantity,
        });
    }

    // 4. Reserve client order ID, record ledger entry, and return Accepted
    used_client_order_ids_.insert(ClientOrderKey{
        .trader_id = command.trader_id,
        .client_order_id = command.client_order_id,
    });
    order_records_.emplace(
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

    return AddOrderResult{
        .outcome = AcceptedEvent{
            .order_id = order_id,
            .trader_id = command.trader_id,
            .client_order_id = command.client_order_id,
            .symbol = command.symbol,
            .sequence = sequence,
            .timestamp = timestamp,
        },
        .trades = std::move(trades),
    };
}

CancelOrderResult ReferenceMatcher::cancelOrder(
    const CancelOrderCommand& command, SeqNo sequence, Timestamp timestamp) {
    /* Validates ownership and status, removes the resting order, and records cancel qty. */

    // 1. Validate access
    if (const auto error = validateCancelOrder(command)) {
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

    // 2. Remove from open orders and update the ledger
    const auto open_index = findOpenOrderIndex(command.order_id);
    if (open_index.has_value()) {
        open_orders_.erase(open_orders_.begin() +
                           static_cast<std::ptrdiff_t>(*open_index));
    }

    OrderRecord& record = order_records_.at(command.order_id);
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

ModifyOrderResult ReferenceMatcher::modifyOrder(
    const ModifyOrderCommand& command, SeqNo sequence, Timestamp timestamp) {
    /* Validates and applies an order modify using linear search and simple vector edits.
     * Same price without increasing quantity keeps sequence; other changes update it. */

    // 1. Validate access, immutable fields, and new price/quantity
    if (const auto error = validateModifyOrder(command)) {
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

    OrderRecord& record = order_records_.at(command.order_id);
    const auto open_index = findOpenOrderIndex(command.order_id);
    const Quantity new_open_quantity =
        command.new_total_quantity - record.filled_quantity;

    // 2. Same price and not increasing quantity: update in place (keep sequence)
    if (command.new_price == record.price &&
        command.new_total_quantity <= record.total_quantity) {
        open_orders_[*open_index].order.quantity = command.new_total_quantity;
        open_orders_[*open_index].remaining_quantity = new_open_quantity;
        record.total_quantity = command.new_total_quantity;
        record.open_quantity = new_open_quantity;
        return ModifyOrderResult{
            .outcome = makeModifiedEvent(record, sequence, timestamp),
            .trades = {},
        };
    }

    // 3. Remove before matching so it loses queue priority and cannot self-match
    open_orders_.erase(open_orders_.begin() +
                       static_cast<std::ptrdiff_t>(*open_index));

    std::vector<TradeEvent> trades;
    const Quantity remaining_quantity =
        matchOrders(record.symbol, record.trader_id, record.order_id,
                    record.side, command.new_price, new_open_quantity, sequence,
                    timestamp, trades);

    // 4. Re-add any leftover quantity with the new price, total quantity, and sequence
    if (remaining_quantity > 0) {
        open_orders_.push_back(RestingOrder{
            .order = Order{
                .symbol = record.symbol,
                .trader_id = record.trader_id,
                .order_id = record.order_id,
                .client_order_id = record.client_order_id,
                .side = record.side,
                .type = OrderType::limit,
                .price = command.new_price,
                .quantity = command.new_total_quantity,
                .sequence = sequence,
            },
            .remaining_quantity = remaining_quantity,
        });
    }

    // 5. Update the ledger with reconciled quantities
    const Quantity filled_now = new_open_quantity - remaining_quantity;
    record.price = command.new_price;
    record.total_quantity = command.new_total_quantity;
    record.filled_quantity += filled_now;
    record.open_quantity = remaining_quantity;
    record.status =
        remaining_quantity == 0 ? OrderStatus::filled : OrderStatus::open;

    return ModifyOrderResult{
        .outcome = makeModifiedEvent(record, sequence, timestamp),
        .trades = std::move(trades),
    };
}

}  // namespace stock_exchange::matching_core::reference

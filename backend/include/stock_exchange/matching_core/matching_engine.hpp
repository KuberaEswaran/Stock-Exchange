#pragma once

#include <cstddef>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <vector>

#include <stock_exchange/matching_core/order_book.hpp>

namespace stock_exchange::matching_core {

struct AddOrderCommand {
    TraderId trader_id{};
    ClientOrderId client_order_id{};
    SymbolId symbol{};
    Side side{};
    OrderType type{OrderType::limit};
    PriceTicks price{};
    Quantity quantity{};
};

enum class AddOrderError {
    unknown_symbol,
    unsupported_order_type,
    invalid_price,
    invalid_quantity,
    duplicate_client_order_id,
    order_id_exhausted,
    order_id_collision,
};

struct AcceptedEvent {
    OrderId order_id{};
    TraderId trader_id{};
    ClientOrderId client_order_id{};
    SymbolId symbol{};
    SeqNo sequence{};
    Timestamp timestamp{};
};

struct RejectedEvent {
    TraderId trader_id{};
    ClientOrderId client_order_id{};
    AddOrderError reason{};
    SeqNo sequence{};
    Timestamp timestamp{};
};

// Carries both sides so the gateway can notify buyer and seller.
struct TradeEvent {
    SymbolId symbol{};
    TraderId buyer_trader_id{};
    OrderId buyer_order_id{};
    TraderId seller_trader_id{};
    OrderId seller_order_id{};
    PriceTicks price{};
    Quantity quantity{};
    SeqNo sequence{};
    Timestamp timestamp{};
};

struct AddOrderResult {
    std::variant<AcceptedEvent, RejectedEvent> outcome{};
    std::vector<TradeEvent> trades{};
};

enum class OrderStatus {
    open,
    filled,
    cancelled,
};

// Kept after fill or cancel so total == filled + open + cancelled stays checkable.
struct OrderRecord {
    OrderId order_id{};
    TraderId trader_id{};
    ClientOrderId client_order_id{};
    SymbolId symbol{};
    Side side{};
    PriceTicks price{};
    Quantity total_quantity{};
    Quantity filled_quantity{};
    Quantity open_quantity{};
    Quantity cancelled_quantity{};
    OrderStatus status{OrderStatus::open};
};

struct CancelOrderCommand {
    TraderId trader_id{};
    OrderId order_id{};
};

enum class CancelOrderError {
    order_not_found,
    wrong_owner,
    order_not_open,
};

struct CancelledEvent {
    OrderId order_id{};
    TraderId trader_id{};
    ClientOrderId client_order_id{};
    SymbolId symbol{};
    Quantity cancelled_quantity{};
    SeqNo sequence{};
    Timestamp timestamp{};
};

struct CancelRejectedEvent {
    TraderId trader_id{};
    OrderId order_id{};
    CancelOrderError reason{};
    SeqNo sequence{};
    Timestamp timestamp{};
};

struct CancelOrderResult {
    std::variant<CancelledEvent, CancelRejectedEvent> outcome{};
};

// new_total_quantity is the full order size, not just remaining open quantity.
struct ModifyOrderCommand {
    TraderId trader_id{};
    OrderId order_id{};
    SymbolId symbol{};
    Side side{};
    PriceTicks new_price{};
    Quantity new_total_quantity{};
};

enum class ModifyOrderError {
    order_not_found,
    wrong_owner,
    order_not_open,
    cannot_change_symbol,
    cannot_change_side,
    invalid_price,
    invalid_quantity,
    order_id_collision,
};

struct ModifiedEvent {
    OrderId order_id{};
    TraderId trader_id{};
    ClientOrderId client_order_id{};
    SymbolId symbol{};
    PriceTicks new_price{};
    Quantity new_total_quantity{};
    Quantity open_quantity{};
    SeqNo sequence{};
    Timestamp timestamp{};
};

struct ModifyRejectedEvent {
    TraderId trader_id{};
    OrderId order_id{};
    ModifyOrderError reason{};
    SeqNo sequence{};
    Timestamp timestamp{};
};

struct ModifyOrderResult {
    std::variant<ModifiedEvent, ModifyRejectedEvent> outcome{};
    std::vector<TradeEvent> trades{};
};

// Holds all engine state needed for deterministic processing.
class MatchingState {
public:
    bool addSymbol(SymbolId symbol);
    // Highest buy or lowest sell waiting order for a symbol.
    std::optional<RestingOrder> bestOrder(SymbolId symbol, Side side) const;
    // Returns the order ledger record even after fill or cancel.
    std::optional<OrderRecord> orderRecord(OrderId order_id) const;

private:
    friend class MatchingEngine;

    struct ActiveOrderLocation {
        SymbolId symbol{};
        TraderId trader_id{};
    };

    struct ClientOrderKey {
        TraderId trader_id{};
        ClientOrderId client_order_id{};

        bool operator==(const ClientOrderKey&) const = default;
    };

    struct ClientOrderKeyHash {
        std::size_t operator()(const ClientOrderKey& key) const noexcept;
    };

    std::unordered_set<SymbolId> symbols_;
    std::unordered_set<ClientOrderKey, ClientOrderKeyHash> used_client_order_ids_;
    std::unordered_map<SymbolId, OrderBook> order_books_;
    std::unordered_map<OrderId, ActiveOrderLocation> active_orders_;
    std::unordered_map<OrderId, OrderRecord> order_records_;
    OrderId next_order_id_{1};
};

// Pure logic only: no I/O, threads, logging, or system clock calls.
class MatchingEngine {
public:
    // Validates, matches crossing orders, and rests any leftover quantity.
    static AddOrderResult addOrder(MatchingState& state,
                                   const AddOrderCommand& command,
                                   SeqNo sequence,
                                   Timestamp timestamp);

    // Only the owning trader_id can cancel an open order; client order ID stays used.
    static CancelOrderResult cancelOrder(MatchingState& state,
                                         const CancelOrderCommand& command,
                                         SeqNo sequence,
                                         Timestamp timestamp);

    // Reducing quantity at the same price keeps queue position; other changes lose it.
    static ModifyOrderResult modifyOrder(MatchingState& state,
                                         const ModifyOrderCommand& command,
                                         SeqNo sequence,
                                         Timestamp timestamp);

private:
    struct IncomingOrder {
        SymbolId symbol{};
        TraderId trader_id{};
        OrderId order_id{};
        Side side{};
        PriceTicks price{};
        Quantity quantity{};
    };

    enum class OpenOrderCheckError {
        order_not_found,
        wrong_owner,
        order_not_open,
    };

    static std::optional<OpenOrderCheckError> checkOpenOrderAccess(
        const MatchingState& state, TraderId trader_id, OrderId order_id);

    static std::optional<AddOrderError> validateAddOrder(
        const MatchingState& state, const AddOrderCommand& command);

    static std::optional<CancelOrderError> validateCancelOrder(
        const MatchingState& state, const CancelOrderCommand& command);

    static std::optional<ModifyOrderError> validateModifyOrder(
        const MatchingState& state, const ModifyOrderCommand& command);

    static OrderId allocateOrderId(MatchingState& state);

    static std::optional<TradeEvent> executeTrade(
        MatchingState& state,
        OrderBook& order_book,
        const RestingOrder& waiting_order,
        const IncomingOrder& incoming_order,
        Quantity traded_quantity,
        SeqNo sequence,
        Timestamp timestamp);

    static Quantity matchAgainstBook(
        MatchingState& state,
        OrderBook& order_book,
        const IncomingOrder& incoming_order,
        SeqNo sequence,
        Timestamp timestamp,
        std::vector<TradeEvent>& trades);

    static bool restRemainingOrder(
        MatchingState& state,
        OrderBook& order_book,
        const Order& order,
        Quantity remaining_quantity);

    static AcceptedEvent recordAcceptedOrder(
        MatchingState& state,
        const AddOrderCommand& command,
        OrderId order_id,
        Quantity remaining_quantity,
        SeqNo sequence,
        Timestamp timestamp);

    static ModifyOrderResult modifyOrderInPlace(
        OrderBook& order_book,
        OrderRecord& record,
        const ModifyOrderCommand& command,
        Quantity new_open_quantity,
        SeqNo sequence,
        Timestamp timestamp);

    static ModifyOrderResult modifyOrderWithRequeue(
        MatchingState& state,
        OrderBook& order_book,
        OrderRecord& record,
        const ModifyOrderCommand& command,
        Quantity new_open_quantity,
        SeqNo sequence,
        Timestamp timestamp);
};

}  // namespace stock_exchange::matching_core

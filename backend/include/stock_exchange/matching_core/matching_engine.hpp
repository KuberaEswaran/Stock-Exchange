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

// Holds all engine state needed for deterministic processing.
class MatchingState {
public:
    bool addSymbol(SymbolId symbol);
    // Highest buy or lowest sell waiting order for a symbol.
    std::optional<RestingOrder> bestOrder(SymbolId symbol, Side side) const;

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

    // Removes an open order only if owned by trader_id.
    static bool removeOrder(MatchingState& state,
                            TraderId trader_id,
                            OrderId order_id);

private:
    static std::optional<AddOrderError> validateAddOrder(
        const MatchingState& state, const AddOrderCommand& command);

    static OrderId allocateOrderId(MatchingState& state);

    static std::optional<TradeEvent> executeTrade(
        MatchingState& state,
        OrderBook& order_book,
        const RestingOrder& waiting_order,
        const AddOrderCommand& command,
        OrderId incoming_order_id,
        Quantity traded_quantity,
        SeqNo sequence,
        Timestamp timestamp);

    static Quantity matchAgainstBook(
        MatchingState& state,
        OrderBook& order_book,
        const AddOrderCommand& command,
        OrderId incoming_order_id,
        SeqNo sequence,
        Timestamp timestamp,
        std::vector<TradeEvent>& trades);

    static bool restRemainingOrder(
        MatchingState& state,
        OrderBook& order_book,
        const AddOrderCommand& command,
        OrderId order_id,
        Quantity remaining_quantity,
        SeqNo sequence);

    static AcceptedEvent recordAcceptedOrder(
        MatchingState& state,
        const AddOrderCommand& command,
        OrderId order_id,
        SeqNo sequence,
        Timestamp timestamp);
};

}  // namespace stock_exchange::matching_core
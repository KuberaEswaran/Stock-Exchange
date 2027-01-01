#pragma once

#include <cstddef>
#include <limits>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <stock_exchange/matching_core/matching_engine.hpp>

namespace stock_exchange::matching_core::reference {

// Simple linear-scan reference matcher used to cross-check MatchingEngine.
class ReferenceMatcher {
public:
    bool addSymbol(SymbolId symbol);
    std::optional<RestingOrder> bestOrder(SymbolId symbol, Side side) const;
    std::optional<OrderRecord> orderRecord(OrderId order_id) const;

    AddOrderResult addOrder(const AddOrderCommand& command,
                            SeqNo sequence,
                            Timestamp timestamp);
    CancelOrderResult cancelOrder(const CancelOrderCommand& command,
                                  SeqNo sequence,
                                  Timestamp timestamp);
    ModifyOrderResult modifyOrder(const ModifyOrderCommand& command,
                                  SeqNo sequence,
                                  Timestamp timestamp);

private:
    struct ClientOrderKey {
        TraderId trader_id{};
        ClientOrderId client_order_id{};

        bool operator==(const ClientOrderKey&) const = default;
    };

    struct ClientOrderKeyHash {
        std::size_t operator()(const ClientOrderKey& key) const noexcept;
    };

    enum class OpenOrderCheckError {
        order_not_found,
        wrong_owner,
        order_not_open,
    };

    std::optional<OpenOrderCheckError> checkOpenOrderAccess(
        TraderId trader_id, OrderId order_id) const;
    std::optional<AddOrderError> validateAddOrder(
        const AddOrderCommand& command) const;
    std::optional<CancelOrderError> validateCancelOrder(
        const CancelOrderCommand& command) const;
    std::optional<ModifyOrderError> validateModifyOrder(
        const ModifyOrderCommand& command) const;

    std::optional<std::size_t> findBestOrderIndex(SymbolId symbol,
                                                  Side side) const;
    std::optional<std::size_t> findOpenOrderIndex(OrderId order_id) const;

    OrderId allocateOrderId();
    Quantity matchOrders(SymbolId symbol,
                         TraderId trader_id,
                         OrderId order_id,
                         Side side,
                         PriceTicks price,
                         Quantity quantity,
                         SeqNo sequence,
                         Timestamp timestamp,
                         std::vector<TradeEvent>& trades);

    std::unordered_set<SymbolId> symbols_;
    std::unordered_set<ClientOrderKey, ClientOrderKeyHash> used_client_order_ids_;
    std::vector<RestingOrder> open_orders_;
    std::unordered_map<OrderId, OrderRecord> order_records_;
    OrderId next_order_id_{1};
};

}  // namespace stock_exchange::matching_core::reference

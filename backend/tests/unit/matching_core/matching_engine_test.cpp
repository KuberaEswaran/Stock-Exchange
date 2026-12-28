#include <gtest/gtest.h>

#include <variant>

#include <stock_exchange/matching_core/matching_engine.hpp>

namespace stock_exchange::matching_core {
namespace {

MatchingState makeStateWithSymbols(
    std::initializer_list<SymbolId> symbols = {1, 2}) {
    MatchingState state;
    for (const SymbolId symbol : symbols) {
        state.addSymbol(symbol);
    }
    return state;
}

AddOrderCommand makeCommand(TraderId trader_id,
                            ClientOrderId client_order_id,
                            SymbolId symbol = 1,
                            Side side = Side::buy,
                            PriceTicks price = 100,
                            Quantity quantity = 10,
                            OrderType type = OrderType::limit) {
    return AddOrderCommand{
        .trader_id = trader_id,
        .client_order_id = client_order_id,
        .symbol = symbol,
        .side = side,
        .type = type,
        .price = price,
        .quantity = quantity,
    };
}

void assertBookNotCrossed(const MatchingState& state, SymbolId symbol) {
    const auto best_bid = state.bestOrder(symbol, Side::buy);
    const auto best_ask = state.bestOrder(symbol, Side::sell);
    if (best_bid.has_value() && best_ask.has_value()) {
        EXPECT_LT(best_bid->order.price, best_ask->order.price);
    }
}

void assertQuantityReconciled(const MatchingState& state, OrderId order_id) {
    const auto record = state.orderRecord(order_id);
    ASSERT_TRUE(record.has_value());
    EXPECT_EQ(record->total_quantity,
              record->filled_quantity + record->open_quantity +
                  record->cancelled_quantity);
}

CancelOrderCommand makeCancel(TraderId trader_id, OrderId order_id) {
    return CancelOrderCommand{
        .trader_id = trader_id,
        .order_id = order_id,
    };
}

ModifyOrderCommand makeModify(TraderId trader_id,
                              OrderId order_id,
                              SymbolId symbol,
                              Side side,
                              PriceTicks new_price,
                              Quantity new_total_quantity) {
    return ModifyOrderCommand{
        .trader_id = trader_id,
        .order_id = order_id,
        .symbol = symbol,
        .side = side,
        .new_price = new_price,
        .new_total_quantity = new_total_quantity,
    };
}

TEST(MatchingEngineTest, AddOrder_GeneratesIncreasingOrderIds) {
    MatchingState state = makeStateWithSymbols();

    const auto first =
        MatchingEngine::addOrder(state, makeCommand(7, 42, 1), 1, 1000);
    const auto second =
        MatchingEngine::addOrder(state, makeCommand(7, 43, 2), 2, 1001);

    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(first.outcome));
    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(second.outcome));
    EXPECT_EQ(std::get<AcceptedEvent>(first.outcome).order_id, 1);
    EXPECT_EQ(std::get<AcceptedEvent>(second.outcome).order_id, 2);
    EXPECT_EQ(std::get<AcceptedEvent>(first.outcome).sequence, 1);
    EXPECT_EQ(std::get<AcceptedEvent>(first.outcome).timestamp, 1000);
    EXPECT_EQ(std::get<AcceptedEvent>(second.outcome).sequence, 2);
    EXPECT_EQ(std::get<AcceptedEvent>(second.outcome).timestamp, 1001);
}

TEST(MatchingEngineTest, AddOrder_DuplicateTraderAndClientOrderId_RejectsReuse) {
    MatchingState state = makeStateWithSymbols();
    const auto first =
        MatchingEngine::addOrder(state, makeCommand(7, 42), 1, 1000);
    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(first.outcome));

    const auto duplicate =
        MatchingEngine::addOrder(state, makeCommand(7, 42), 2, 1001);

    ASSERT_TRUE(std::holds_alternative<RejectedEvent>(duplicate.outcome));
    EXPECT_EQ(std::get<RejectedEvent>(duplicate.outcome).reason,
              AddOrderError::duplicate_client_order_id);
    EXPECT_EQ(std::get<RejectedEvent>(duplicate.outcome).sequence, 2);
    EXPECT_EQ(std::get<RejectedEvent>(duplicate.outcome).timestamp, 1001);
    EXPECT_TRUE(duplicate.trades.empty());
}

TEST(MatchingEngineTest, AddOrder_DuplicateClientOrderIdOnAnotherSymbol_RejectsReuse) {
    MatchingState state = makeStateWithSymbols();
    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(
        MatchingEngine::addOrder(state, makeCommand(7, 42, 1), 1, 1000).outcome));

    const auto duplicate =
        MatchingEngine::addOrder(state, makeCommand(7, 42, 2), 2, 1001);

    ASSERT_TRUE(std::holds_alternative<RejectedEvent>(duplicate.outcome));
    EXPECT_EQ(std::get<RejectedEvent>(duplicate.outcome).reason,
              AddOrderError::duplicate_client_order_id);
}

TEST(MatchingEngineTest, AddOrder_DuplicateClientOrderIdAfterCancel_RejectsReuse) {
    MatchingState state = makeStateWithSymbols();
    const auto first =
        MatchingEngine::addOrder(state, makeCommand(7, 42), 1, 1000);
    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(first.outcome));
    const OrderId order_id = std::get<AcceptedEvent>(first.outcome).order_id;
    const auto cancelled =
        MatchingEngine::cancelOrder(state, makeCancel(7, order_id), 2, 1001);
    ASSERT_TRUE(std::holds_alternative<CancelledEvent>(cancelled.outcome));

    const auto duplicate =
        MatchingEngine::addOrder(state, makeCommand(7, 42), 3, 1002);

    ASSERT_TRUE(std::holds_alternative<RejectedEvent>(duplicate.outcome));
    EXPECT_EQ(std::get<RejectedEvent>(duplicate.outcome).reason,
              AddOrderError::duplicate_client_order_id);
}

TEST(MatchingEngineTest, AddOrder_DuplicateClientOrderIdAfterImmediateFullFill_RejectsReuse) {
    MatchingState state = makeStateWithSymbols();
    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(
        MatchingEngine::addOrder(
            state, makeCommand(1, 10, 1, Side::sell, 100, 10), 1, 1000)
            .outcome));
    const auto buy = MatchingEngine::addOrder(
        state, makeCommand(2, 20, 1, Side::buy, 100, 10), 2, 1001);
    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(buy.outcome));
    ASSERT_EQ(buy.trades.size(), 1);

    const auto duplicate = MatchingEngine::addOrder(
        state, makeCommand(2, 20, 1, Side::buy, 100, 5), 3, 1002);

    ASSERT_TRUE(std::holds_alternative<RejectedEvent>(duplicate.outcome));
    EXPECT_EQ(std::get<RejectedEvent>(duplicate.outcome).reason,
              AddOrderError::duplicate_client_order_id);
}

TEST(MatchingEngineTest, AddOrder_SameClientOrderIdFromDifferentTraders_AcceptsBoth) {
    MatchingState state = makeStateWithSymbols();

    const auto first =
        MatchingEngine::addOrder(state, makeCommand(7, 42), 1, 1000);
    const auto second =
        MatchingEngine::addOrder(state, makeCommand(8, 42), 2, 1001);

    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(first.outcome));
    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(second.outcome));
    EXPECT_NE(std::get<AcceptedEvent>(first.outcome).order_id,
              std::get<AcceptedEvent>(second.outcome).order_id);
}

TEST(MatchingEngineTest, CancelOrder_DifferentTrader_RejectsAndKeepsOrderOpen) {
    MatchingState state = makeStateWithSymbols();
    const auto first =
        MatchingEngine::addOrder(state, makeCommand(7, 42), 1, 1000);
    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(first.outcome));
    const OrderId order_id = std::get<AcceptedEvent>(first.outcome).order_id;

    const auto wrong_owner =
        MatchingEngine::cancelOrder(state, makeCancel(8, order_id), 2, 1001);
    ASSERT_TRUE(std::holds_alternative<CancelRejectedEvent>(wrong_owner.outcome));
    EXPECT_EQ(std::get<CancelRejectedEvent>(wrong_owner.outcome).reason,
              CancelOrderError::wrong_owner);
    EXPECT_TRUE(state.bestOrder(1, Side::buy).has_value());

    const auto valid_cancel =
        MatchingEngine::cancelOrder(state, makeCancel(7, order_id), 3, 1002);
    ASSERT_TRUE(std::holds_alternative<CancelledEvent>(valid_cancel.outcome));
    const auto& cancelled = std::get<CancelledEvent>(valid_cancel.outcome);
    EXPECT_EQ(cancelled.order_id, order_id);
    EXPECT_EQ(cancelled.trader_id, 7);
    EXPECT_EQ(cancelled.client_order_id, 42);
    EXPECT_EQ(cancelled.cancelled_quantity, 10);
    EXPECT_EQ(cancelled.sequence, 3);
    EXPECT_EQ(cancelled.timestamp, 1002);
    EXPECT_FALSE(state.bestOrder(1, Side::buy).has_value());
    assertQuantityReconciled(state, order_id);
}

TEST(MatchingEngineTest, AddOrder_UnknownSymbol_RejectsWithoutCreatingBook) {
    MatchingState state = makeStateWithSymbols({1});

    const auto result =
        MatchingEngine::addOrder(state, makeCommand(7, 1, 99), 1, 1000);

    ASSERT_TRUE(std::holds_alternative<RejectedEvent>(result.outcome));
    EXPECT_EQ(std::get<RejectedEvent>(result.outcome).reason,
              AddOrderError::unknown_symbol);
    EXPECT_FALSE(state.bestOrder(99, Side::buy).has_value());
}

TEST(MatchingEngineTest, AddOrder_MarketOrder_RejectsAsUnsupported) {
    MatchingState state = makeStateWithSymbols();

    const auto result = MatchingEngine::addOrder(
        state,
        makeCommand(7, 1, 1, Side::buy, 100, 10, OrderType::market),
        1,
        1000);

    ASSERT_TRUE(std::holds_alternative<RejectedEvent>(result.outcome));
    EXPECT_EQ(std::get<RejectedEvent>(result.outcome).reason,
              AddOrderError::unsupported_order_type);
}

TEST(MatchingEngineTest, AddOrder_NonPositivePrice_RejectsAndAllowsIdReuse) {
    MatchingState state = makeStateWithSymbols();

    const auto zero_price = MatchingEngine::addOrder(
        state, makeCommand(7, 1, 1, Side::buy, 0, 10), 1, 1000);
    const auto negative_price = MatchingEngine::addOrder(
        state, makeCommand(7, 1, 1, Side::buy, -5, 10), 2, 1001);
    const auto valid_retry = MatchingEngine::addOrder(
        state, makeCommand(7, 1, 1, Side::buy, 100, 10), 3, 1002);

    ASSERT_TRUE(std::holds_alternative<RejectedEvent>(zero_price.outcome));
    EXPECT_EQ(std::get<RejectedEvent>(zero_price.outcome).reason,
              AddOrderError::invalid_price);
    ASSERT_TRUE(std::holds_alternative<RejectedEvent>(negative_price.outcome));
    EXPECT_EQ(std::get<RejectedEvent>(negative_price.outcome).reason,
              AddOrderError::invalid_price);
    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(valid_retry.outcome));
    EXPECT_EQ(std::get<AcceptedEvent>(valid_retry.outcome).order_id, 1);
}

TEST(MatchingEngineTest, AddOrder_ZeroQuantity_RejectsWithoutMutatingBook) {
    MatchingState state = makeStateWithSymbols();

    const auto result = MatchingEngine::addOrder(
        state, makeCommand(7, 1, 1, Side::buy, 100, 0), 1, 1000);

    ASSERT_TRUE(std::holds_alternative<RejectedEvent>(result.outcome));
    EXPECT_EQ(std::get<RejectedEvent>(result.outcome).reason,
              AddOrderError::invalid_quantity);
    EXPECT_FALSE(state.bestOrder(1, Side::buy).has_value());
}

TEST(MatchingEngineTest, AddOrder_NonCrossingOrder_RestsWithNoTrades) {
    MatchingState state = makeStateWithSymbols();
    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(
        MatchingEngine::addOrder(
            state, makeCommand(1, 1, 1, Side::sell, 101, 5), 1, 1000)
            .outcome));

    const auto buy = MatchingEngine::addOrder(
        state, makeCommand(2, 2, 1, Side::buy, 100, 10), 2, 1001);

    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(buy.outcome));
    EXPECT_TRUE(buy.trades.empty());
    const auto best_bid = state.bestOrder(1, Side::buy);
    ASSERT_TRUE(best_bid.has_value());
    EXPECT_EQ(best_bid->order.price, 100);
    EXPECT_EQ(best_bid->remaining_quantity, 10);
    assertBookNotCrossed(state, 1);
}

TEST(MatchingEngineTest, AddOrder_ExactFullFill_RemovesRestingOrderAndEmitsTrade) {
    MatchingState state = makeStateWithSymbols();
    const auto sell = MatchingEngine::addOrder(
        state, makeCommand(10, 1, 1, Side::sell, 100, 10), 1, 1000);
    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(sell.outcome));
    const OrderId sell_id = std::get<AcceptedEvent>(sell.outcome).order_id;

    const auto buy = MatchingEngine::addOrder(
        state, makeCommand(20, 2, 1, Side::buy, 105, 10), 2, 2000);

    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(buy.outcome));
    const OrderId buy_id = std::get<AcceptedEvent>(buy.outcome).order_id;
    ASSERT_EQ(buy.trades.size(), 1);
    const TradeEvent& trade = buy.trades[0];
    EXPECT_EQ(trade.symbol, 1);
    EXPECT_EQ(trade.buyer_trader_id, 20);
    EXPECT_EQ(trade.buyer_order_id, buy_id);
    EXPECT_EQ(trade.seller_trader_id, 10);
    EXPECT_EQ(trade.seller_order_id, sell_id);
    EXPECT_EQ(trade.price, 100);
    EXPECT_EQ(trade.quantity, 10);
    EXPECT_EQ(trade.sequence, 2);
    EXPECT_EQ(trade.timestamp, 2000);
    EXPECT_FALSE(state.bestOrder(1, Side::sell).has_value());
    EXPECT_FALSE(state.bestOrder(1, Side::buy).has_value());
    const auto sell_cancel =
        MatchingEngine::cancelOrder(state, makeCancel(10, sell_id), 3, 2001);
    const auto buy_cancel =
        MatchingEngine::cancelOrder(state, makeCancel(20, buy_id), 4, 2002);
    ASSERT_TRUE(std::holds_alternative<CancelRejectedEvent>(sell_cancel.outcome));
    EXPECT_EQ(std::get<CancelRejectedEvent>(sell_cancel.outcome).reason,
              CancelOrderError::order_not_open);
    ASSERT_TRUE(std::holds_alternative<CancelRejectedEvent>(buy_cancel.outcome));
    EXPECT_EQ(std::get<CancelRejectedEvent>(buy_cancel.outcome).reason,
              CancelOrderError::order_not_open);
    assertQuantityReconciled(state, sell_id);
    assertQuantityReconciled(state, buy_id);
}

TEST(MatchingEngineTest, AddOrder_IncomingSellCrossesRestingBuy_TradesAtRestingBidPrice) {
    MatchingState state = makeStateWithSymbols();
    const auto buy = MatchingEngine::addOrder(
        state, makeCommand(10, 1, 1, Side::buy, 105, 8), 1, 1000);
    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(buy.outcome));

    const auto sell = MatchingEngine::addOrder(
        state, makeCommand(20, 2, 1, Side::sell, 99, 8), 2, 2000);

    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(sell.outcome));
    ASSERT_EQ(sell.trades.size(), 1);
    EXPECT_EQ(sell.trades[0].price, 105);
    EXPECT_EQ(sell.trades[0].buyer_trader_id, 10);
    EXPECT_EQ(sell.trades[0].seller_trader_id, 20);
    EXPECT_LE(sell.trades[0].price, 105);
    EXPECT_GE(sell.trades[0].price, 99);
}

TEST(MatchingEngineTest, AddOrder_PartialFillOfIncoming_RestsLeftoverWithOriginalQuantity) {
    MatchingState state = makeStateWithSymbols();
    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(
        MatchingEngine::addOrder(
            state, makeCommand(10, 1, 1, Side::sell, 100, 4), 1, 1000)
            .outcome));

    const auto buy = MatchingEngine::addOrder(
        state, makeCommand(20, 2, 1, Side::buy, 100, 10), 2, 1001);

    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(buy.outcome));
    ASSERT_EQ(buy.trades.size(), 1);
    EXPECT_EQ(buy.trades[0].quantity, 4);
    EXPECT_FALSE(state.bestOrder(1, Side::sell).has_value());
    const auto resting_buy = state.bestOrder(1, Side::buy);
    ASSERT_TRUE(resting_buy.has_value());
    EXPECT_EQ(resting_buy->order.order_id,
              std::get<AcceptedEvent>(buy.outcome).order_id);
    EXPECT_EQ(resting_buy->order.quantity, 10);
    EXPECT_EQ(resting_buy->remaining_quantity, 6);
    assertBookNotCrossed(state, 1);
}

TEST(MatchingEngineTest, AddOrder_MultiLevelMatch_MatchesBestPriceThenFifoOrder) {
    MatchingState state = makeStateWithSymbols();
    const auto sell1 = MatchingEngine::addOrder(
        state, makeCommand(1, 1, 1, Side::sell, 100, 10), 1, 100);
    const auto sell2 = MatchingEngine::addOrder(
        state, makeCommand(2, 2, 1, Side::sell, 99, 5), 2, 101);
    const auto sell3 = MatchingEngine::addOrder(
        state, makeCommand(3, 3, 1, Side::sell, 100, 5), 3, 102);
    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(sell1.outcome));
    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(sell2.outcome));
    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(sell3.outcome));
    const OrderId sell1_id = std::get<AcceptedEvent>(sell1.outcome).order_id;
    const OrderId sell2_id = std::get<AcceptedEvent>(sell2.outcome).order_id;
    const OrderId sell3_id = std::get<AcceptedEvent>(sell3.outcome).order_id;

    const auto buy = MatchingEngine::addOrder(
        state, makeCommand(4, 4, 1, Side::buy, 100, 12), 4, 200);

    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(buy.outcome));
    ASSERT_EQ(buy.trades.size(), 2);

    EXPECT_EQ(buy.trades[0].seller_order_id, sell2_id);
    EXPECT_EQ(buy.trades[0].price, 99);
    EXPECT_EQ(buy.trades[0].quantity, 5);

    EXPECT_EQ(buy.trades[1].seller_order_id, sell1_id);
    EXPECT_EQ(buy.trades[1].price, 100);
    EXPECT_EQ(buy.trades[1].quantity, 7);

    EXPECT_FALSE(state.bestOrder(1, Side::buy).has_value());
    const auto first_remaining = state.bestOrder(1, Side::sell);
    ASSERT_TRUE(first_remaining.has_value());
    EXPECT_EQ(first_remaining->order.order_id, sell1_id);
    EXPECT_EQ(first_remaining->remaining_quantity, 3);

    ASSERT_TRUE(std::holds_alternative<CancelledEvent>(
        MatchingEngine::cancelOrder(state, makeCancel(1, sell1_id), 5, 201)
            .outcome));
    const auto second_remaining = state.bestOrder(1, Side::sell);
    ASSERT_TRUE(second_remaining.has_value());
    EXPECT_EQ(second_remaining->order.order_id, sell3_id);
    EXPECT_EQ(second_remaining->remaining_quantity, 5);
    assertQuantityReconciled(state, sell1_id);
    assertQuantityReconciled(state, sell2_id);
    assertQuantityReconciled(state, sell3_id);
    assertBookNotCrossed(state, 1);
}

TEST(MatchingEngineTest, AddOrder_SamePriceWithOutOfOrderTimestamp_UsesSequenceOrder) {
    MatchingState state = makeStateWithSymbols();
    const auto first = MatchingEngine::addOrder(
        state, makeCommand(1, 1, 1, Side::sell, 100, 5), 1, 9999);
    const auto second = MatchingEngine::addOrder(
        state, makeCommand(2, 2, 1, Side::sell, 100, 5), 2, 1000);
    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(first.outcome));
    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(second.outcome));

    const auto buy = MatchingEngine::addOrder(
        state, makeCommand(3, 3, 1, Side::buy, 100, 5), 3, 2000);

    ASSERT_EQ(buy.trades.size(), 1);
    EXPECT_EQ(buy.trades[0].seller_order_id,
              std::get<AcceptedEvent>(first.outcome).order_id);
    EXPECT_EQ(buy.trades[0].timestamp, 2000);
}

TEST(MatchingEngineTest, CancelOrder_UnknownOrAlreadyCancelledOrNonOwner_RejectsProperly) {
    MatchingState state = makeStateWithSymbols();
    const auto unknown =
        MatchingEngine::cancelOrder(state, makeCancel(1, 999), 1, 100);
    ASSERT_TRUE(std::holds_alternative<CancelRejectedEvent>(unknown.outcome));
    EXPECT_EQ(std::get<CancelRejectedEvent>(unknown.outcome).reason,
              CancelOrderError::order_not_found);

    const auto buy =
        MatchingEngine::addOrder(state, makeCommand(1, 1, 1, Side::buy, 100, 10), 2, 101);
    const OrderId order_id = std::get<AcceptedEvent>(buy.outcome).order_id;
    ASSERT_TRUE(std::holds_alternative<CancelledEvent>(
        MatchingEngine::cancelOrder(state, makeCancel(1, order_id), 3, 102).outcome));

    // Non-owner receives wrong_owner even after the order is closed
    const auto closed_non_owner =
        MatchingEngine::cancelOrder(state, makeCancel(2, order_id), 4, 103);
    ASSERT_TRUE(std::holds_alternative<CancelRejectedEvent>(closed_non_owner.outcome));
    EXPECT_EQ(std::get<CancelRejectedEvent>(closed_non_owner.outcome).reason,
              CancelOrderError::wrong_owner);

    const auto already_cancelled =
        MatchingEngine::cancelOrder(state, makeCancel(1, order_id), 5, 104);
    ASSERT_TRUE(std::holds_alternative<CancelRejectedEvent>(already_cancelled.outcome));
    EXPECT_EQ(std::get<CancelRejectedEvent>(already_cancelled.outcome).reason,
              CancelOrderError::order_not_open);
    assertQuantityReconciled(state, order_id);
}

TEST(MatchingEngineTest, CancelOrder_PartiallyFilledOrder_RecordsFilledAndCancelledQuantities) {
    MatchingState state = makeStateWithSymbols();
    const auto sell = MatchingEngine::addOrder(
        state, makeCommand(1, 1, 1, Side::sell, 100, 10), 1, 100);
    const OrderId sell_id = std::get<AcceptedEvent>(sell.outcome).order_id;
    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(
        MatchingEngine::addOrder(
            state, makeCommand(2, 2, 1, Side::buy, 100, 4), 2, 101)
            .outcome));

    const auto cancelled =
        MatchingEngine::cancelOrder(state, makeCancel(1, sell_id), 3, 102);

    ASSERT_TRUE(std::holds_alternative<CancelledEvent>(cancelled.outcome));
    EXPECT_EQ(std::get<CancelledEvent>(cancelled.outcome).cancelled_quantity, 6);
    const auto record = state.orderRecord(sell_id);
    ASSERT_TRUE(record.has_value());
    EXPECT_EQ(record->total_quantity, 10);
    EXPECT_EQ(record->filled_quantity, 4);
    EXPECT_EQ(record->open_quantity, 0);
    EXPECT_EQ(record->cancelled_quantity, 6);
    EXPECT_EQ(record->status, OrderStatus::cancelled);
    assertQuantityReconciled(state, sell_id);
}

TEST(MatchingEngineTest, ModifyOrder_ValidationRejections_LeaveOrderUnchanged) {
    MatchingState state = makeStateWithSymbols();

    // Unknown order
    const auto unknown = MatchingEngine::modifyOrder(
        state, makeModify(1, 999, 1, Side::buy, 100, 10), 1, 100);
    ASSERT_TRUE(std::holds_alternative<ModifyRejectedEvent>(unknown.outcome));
    EXPECT_EQ(std::get<ModifyRejectedEvent>(unknown.outcome).reason,
              ModifyOrderError::order_not_found);

    // Rest a buy order of 10 and partially fill 4
    const auto buy = MatchingEngine::addOrder(
        state, makeCommand(1, 1, 1, Side::buy, 100, 10), 2, 101);
    const OrderId buy_id = std::get<AcceptedEvent>(buy.outcome).order_id;
    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(
        MatchingEngine::addOrder(
            state, makeCommand(2, 2, 1, Side::sell, 100, 4), 3, 102)
            .outcome));

    const auto wrong_owner = MatchingEngine::modifyOrder(
        state, makeModify(9, buy_id, 1, Side::buy, 100, 8), 4, 103);
    EXPECT_EQ(std::get<ModifyRejectedEvent>(wrong_owner.outcome).reason,
              ModifyOrderError::wrong_owner);

    const auto bad_symbol = MatchingEngine::modifyOrder(
        state, makeModify(1, buy_id, 2, Side::buy, 100, 8), 5, 104);
    EXPECT_EQ(std::get<ModifyRejectedEvent>(bad_symbol.outcome).reason,
              ModifyOrderError::cannot_change_symbol);

    const auto bad_side = MatchingEngine::modifyOrder(
        state, makeModify(1, buy_id, 1, Side::sell, 100, 8), 6, 105);
    EXPECT_EQ(std::get<ModifyRejectedEvent>(bad_side.outcome).reason,
              ModifyOrderError::cannot_change_side);

    const auto zero_price = MatchingEngine::modifyOrder(
        state, makeModify(1, buy_id, 1, Side::buy, 0, 8), 7, 106);
    EXPECT_EQ(std::get<ModifyRejectedEvent>(zero_price.outcome).reason,
              ModifyOrderError::invalid_price);

    const auto negative_price = MatchingEngine::modifyOrder(
        state, makeModify(1, buy_id, 1, Side::buy, -5, 8), 8, 107);
    EXPECT_EQ(std::get<ModifyRejectedEvent>(negative_price.outcome).reason,
              ModifyOrderError::invalid_price);

    const auto below_filled = MatchingEngine::modifyOrder(
        state, makeModify(1, buy_id, 1, Side::buy, 100, 3), 9, 108);
    EXPECT_EQ(std::get<ModifyRejectedEvent>(below_filled.outcome).reason,
              ModifyOrderError::invalid_quantity);

    const auto equal_filled = MatchingEngine::modifyOrder(
        state, makeModify(1, buy_id, 1, Side::buy, 100, 4), 10, 109);
    EXPECT_EQ(std::get<ModifyRejectedEvent>(equal_filled.outcome).reason,
              ModifyOrderError::invalid_quantity);

    // Order remains open and unchanged
    const auto best = state.bestOrder(1, Side::buy);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.price, 100);
    EXPECT_EQ(best->order.quantity, 10);
    EXPECT_EQ(best->remaining_quantity, 6);
    assertQuantityReconciled(state, buy_id);

    // Closed order rejects modify
    ASSERT_TRUE(std::holds_alternative<CancelledEvent>(
        MatchingEngine::cancelOrder(state, makeCancel(1, buy_id), 11, 110).outcome));
    const auto closed_modify = MatchingEngine::modifyOrder(
        state, makeModify(1, buy_id, 1, Side::buy, 100, 8), 12, 111);
    EXPECT_EQ(std::get<ModifyRejectedEvent>(closed_modify.outcome).reason,
              ModifyOrderError::order_not_open);
}

TEST(MatchingEngineTest, ModifyOrder_ReduceQuantityAtSamePrice_KeepsQueuePosition) {
    MatchingState state = makeStateWithSymbols();
    const auto first = MatchingEngine::addOrder(
        state, makeCommand(1, 1, 1, Side::sell, 100, 10), 1, 100);
    const auto second = MatchingEngine::addOrder(
        state, makeCommand(2, 2, 1, Side::sell, 100, 10), 2, 101);
    const OrderId first_id = std::get<AcceptedEvent>(first.outcome).order_id;
    const OrderId second_id = std::get<AcceptedEvent>(second.outcome).order_id;

    const auto modified = MatchingEngine::modifyOrder(
        state, makeModify(1, first_id, 1, Side::sell, 100, 6), 3, 102);

    ASSERT_TRUE(std::holds_alternative<ModifiedEvent>(modified.outcome));
    EXPECT_TRUE(modified.trades.empty());
    EXPECT_EQ(std::get<ModifiedEvent>(modified.outcome).open_quantity, 6);
    const auto best = state.bestOrder(1, Side::sell);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.order_id, first_id);
    EXPECT_EQ(best->order.quantity, 6);
    EXPECT_EQ(best->remaining_quantity, 6);

    // No-op modify (same price & quantity) also keeps position
    const auto noop = MatchingEngine::modifyOrder(
        state, makeModify(1, first_id, 1, Side::sell, 100, 6), 4, 103);
    ASSERT_TRUE(std::holds_alternative<ModifiedEvent>(noop.outcome));
    EXPECT_EQ(state.bestOrder(1, Side::sell)->order.order_id, first_id);
    EXPECT_NE(second_id, first_id);
    assertQuantityReconciled(state, first_id);
}

TEST(MatchingEngineTest, ModifyOrder_IncreaseQuantityAtSamePrice_LosesQueuePosition) {
    MatchingState state = makeStateWithSymbols();
    const auto first = MatchingEngine::addOrder(
        state, makeCommand(1, 1, 1, Side::sell, 100, 10), 1, 100);
    const auto second = MatchingEngine::addOrder(
        state, makeCommand(2, 2, 1, Side::sell, 100, 10), 2, 101);
    const OrderId first_id = std::get<AcceptedEvent>(first.outcome).order_id;
    const OrderId second_id = std::get<AcceptedEvent>(second.outcome).order_id;

    const auto modified = MatchingEngine::modifyOrder(
        state, makeModify(1, first_id, 1, Side::sell, 100, 12), 3, 102);

    ASSERT_TRUE(std::holds_alternative<ModifiedEvent>(modified.outcome));
    EXPECT_TRUE(modified.trades.empty());
    const auto best = state.bestOrder(1, Side::sell);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.order_id, second_id);

    ASSERT_TRUE(std::holds_alternative<CancelledEvent>(
        MatchingEngine::cancelOrder(state, makeCancel(2, second_id), 4, 103).outcome));
    const auto next_best = state.bestOrder(1, Side::sell);
    ASSERT_TRUE(next_best.has_value());
    EXPECT_EQ(next_best->order.order_id, first_id);
    EXPECT_EQ(next_best->order.quantity, 12);
    EXPECT_EQ(next_best->remaining_quantity, 12);
    EXPECT_EQ(next_best->order.sequence, 3);
    assertQuantityReconciled(state, first_id);
}

TEST(MatchingEngineTest, ModifyOrder_ChangePriceWithoutCrossing_MovesToBackOfNewLevel) {
    MatchingState state = makeStateWithSymbols();
    const auto order1 = MatchingEngine::addOrder(
        state, makeCommand(1, 1, 1, Side::buy, 99, 5), 1, 100);
    const auto order2 = MatchingEngine::addOrder(
        state, makeCommand(2, 2, 1, Side::buy, 100, 5), 2, 101);
    const OrderId order1_id = std::get<AcceptedEvent>(order1.outcome).order_id;
    const OrderId order2_id = std::get<AcceptedEvent>(order2.outcome).order_id;

    const auto modified = MatchingEngine::modifyOrder(
        state, makeModify(1, order1_id, 1, Side::buy, 100, 5), 3, 102);

    ASSERT_TRUE(std::holds_alternative<ModifiedEvent>(modified.outcome));
    EXPECT_TRUE(modified.trades.empty());
    EXPECT_EQ(state.bestOrder(1, Side::buy)->order.order_id, order2_id);

    ASSERT_TRUE(std::holds_alternative<CancelledEvent>(
        MatchingEngine::cancelOrder(state, makeCancel(2, order2_id), 4, 103).outcome));
    const auto next_best = state.bestOrder(1, Side::buy);
    ASSERT_TRUE(next_best.has_value());
    EXPECT_EQ(next_best->order.order_id, order1_id);
    EXPECT_EQ(next_best->order.price, 100);
    EXPECT_EQ(next_best->order.sequence, 3);
    assertQuantityReconciled(state, order1_id);
}

TEST(MatchingEngineTest, ModifyOrder_CrossingBook_MatchesAtRestingPriceAndReconciles) {
    MatchingState state = makeStateWithSymbols();
    const auto sell1 = MatchingEngine::addOrder(
        state, makeCommand(10, 1, 1, Side::sell, 102, 4), 1, 100);
    const auto sell2 = MatchingEngine::addOrder(
        state, makeCommand(11, 2, 1, Side::sell, 103, 5), 2, 101);
    const auto buy = MatchingEngine::addOrder(
        state, makeCommand(20, 1, 1, Side::buy, 100, 10), 3, 102);
    const OrderId sell1_id = std::get<AcceptedEvent>(sell1.outcome).order_id;
    const OrderId sell2_id = std::get<AcceptedEvent>(sell2.outcome).order_id;
    const OrderId buy_id = std::get<AcceptedEvent>(buy.outcome).order_id;

    const auto modified = MatchingEngine::modifyOrder(
        state, makeModify(20, buy_id, 1, Side::buy, 103, 12), 4, 200);

    ASSERT_TRUE(std::holds_alternative<ModifiedEvent>(modified.outcome));
    ASSERT_EQ(modified.trades.size(), 2);

    EXPECT_EQ(modified.trades[0].seller_trader_id, 10);
    EXPECT_EQ(modified.trades[0].seller_order_id, sell1_id);
    EXPECT_EQ(modified.trades[0].buyer_trader_id, 20);
    EXPECT_EQ(modified.trades[0].buyer_order_id, buy_id);
    EXPECT_EQ(modified.trades[0].price, 102);
    EXPECT_EQ(modified.trades[0].quantity, 4);

    EXPECT_EQ(modified.trades[1].seller_trader_id, 11);
    EXPECT_EQ(modified.trades[1].seller_order_id, sell2_id);
    EXPECT_EQ(modified.trades[1].price, 103);
    EXPECT_EQ(modified.trades[1].quantity, 5);

    const auto resting_buy = state.bestOrder(1, Side::buy);
    ASSERT_TRUE(resting_buy.has_value());
    EXPECT_EQ(resting_buy->order.order_id, buy_id);
    EXPECT_EQ(resting_buy->order.price, 103);
    EXPECT_EQ(resting_buy->order.quantity, 12);
    EXPECT_EQ(resting_buy->remaining_quantity, 3);
    EXPECT_FALSE(state.bestOrder(1, Side::sell).has_value());

    const auto buy_record = state.orderRecord(buy_id);
    ASSERT_TRUE(buy_record.has_value());
    EXPECT_EQ(buy_record->filled_quantity, 9);
    EXPECT_EQ(buy_record->open_quantity, 3);
    EXPECT_EQ(buy_record->status, OrderStatus::open);
    assertQuantityReconciled(state, sell1_id);
    assertQuantityReconciled(state, sell2_id);
    assertQuantityReconciled(state, buy_id);
    assertBookNotCrossed(state, 1);
}

TEST(MatchingEngineTest, ModifyOrder_CrossingFullyFills_ClosesOrderAndReservesId) {
    MatchingState state = makeStateWithSymbols();
    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(
        MatchingEngine::addOrder(
            state, makeCommand(10, 1, 1, Side::sell, 101, 10), 1, 100)
            .outcome));
    const auto buy = MatchingEngine::addOrder(
        state, makeCommand(20, 77, 1, Side::buy, 99, 6), 2, 101);
    const OrderId buy_id = std::get<AcceptedEvent>(buy.outcome).order_id;

    const auto modified = MatchingEngine::modifyOrder(
        state, makeModify(20, buy_id, 1, Side::buy, 102, 6), 3, 102);

    ASSERT_TRUE(std::holds_alternative<ModifiedEvent>(modified.outcome));
    ASSERT_EQ(modified.trades.size(), 1);
    EXPECT_EQ(modified.trades[0].price, 101);
    EXPECT_EQ(modified.trades[0].quantity, 6);
    EXPECT_FALSE(state.bestOrder(1, Side::buy).has_value());

    const auto record = state.orderRecord(buy_id);
    ASSERT_TRUE(record.has_value());
    EXPECT_EQ(record->status, OrderStatus::filled);
    EXPECT_EQ(record->filled_quantity, 6);
    EXPECT_EQ(record->open_quantity, 0);
    assertQuantityReconciled(state, buy_id);

    const auto reuse = MatchingEngine::addOrder(
        state, makeCommand(20, 77, 1, Side::buy, 99, 1), 4, 103);
    ASSERT_TRUE(std::holds_alternative<RejectedEvent>(reuse.outcome));
    EXPECT_EQ(std::get<RejectedEvent>(reuse.outcome).reason,
              AddOrderError::duplicate_client_order_id);
}

TEST(MatchingEngineTest, FullOrderLifecycle_PartialFillModifyDownModifyUpCrossThenCancel_Reconciles) {
    MatchingState state = makeStateWithSymbols();
    const auto buy = MatchingEngine::addOrder(
        state, makeCommand(1, 10, 1, Side::buy, 100, 10), 1, 100);
    const OrderId buy_id = std::get<AcceptedEvent>(buy.outcome).order_id;

    // Partial fill of 4 -> filled=4, open=6
    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(
        MatchingEngine::addOrder(
            state, makeCommand(2, 20, 1, Side::sell, 100, 4), 2, 101)
            .outcome));
    // Modify down to 7 -> total=7, filled=4, open=3
    ASSERT_TRUE(std::holds_alternative<ModifiedEvent>(
        MatchingEngine::modifyOrder(
            state, makeModify(1, buy_id, 1, Side::buy, 100, 7), 3, 102)
            .outcome));
    // Modify to filled (4) rejected
    ASSERT_TRUE(std::holds_alternative<ModifyRejectedEvent>(
        MatchingEngine::modifyOrder(
            state, makeModify(1, buy_id, 1, Side::buy, 100, 4), 4, 103)
            .outcome));
    // Rest sell 2 at 102, modify buy up to (103, 12) -> trades 2 at 102, open=6
    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(
        MatchingEngine::addOrder(
            state, makeCommand(3, 30, 1, Side::sell, 102, 2), 5, 104)
            .outcome));
    const auto crossed = MatchingEngine::modifyOrder(
        state, makeModify(1, buy_id, 1, Side::buy, 103, 12), 6, 105);
    ASSERT_TRUE(std::holds_alternative<ModifiedEvent>(crossed.outcome));
    ASSERT_EQ(crossed.trades.size(), 1);
    EXPECT_EQ(crossed.trades[0].price, 102);
    EXPECT_EQ(crossed.trades[0].quantity, 2);

    // Cancel remaining open 6 -> total=12, filled=6, open=0, cancelled=6
    const auto cancelled =
        MatchingEngine::cancelOrder(state, makeCancel(1, buy_id), 7, 106);
    ASSERT_TRUE(std::holds_alternative<CancelledEvent>(cancelled.outcome));
    EXPECT_EQ(std::get<CancelledEvent>(cancelled.outcome).cancelled_quantity, 6);

    const auto record = state.orderRecord(buy_id);
    ASSERT_TRUE(record.has_value());
    EXPECT_EQ(record->total_quantity, 12);
    EXPECT_EQ(record->filled_quantity, 6);
    EXPECT_EQ(record->open_quantity, 0);
    EXPECT_EQ(record->cancelled_quantity, 6);
    EXPECT_EQ(record->status, OrderStatus::cancelled);
    assertQuantityReconciled(state, buy_id);
}

}  // namespace
}  // namespace stock_exchange::matching_core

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

TEST(MatchingEngineTest, AddOrder_DuplicateClientOrderIdAfterRemoval_RejectsReuse) {
    MatchingState state = makeStateWithSymbols();
    const auto first =
        MatchingEngine::addOrder(state, makeCommand(7, 42), 1, 1000);
    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(first.outcome));
    ASSERT_TRUE(MatchingEngine::removeOrder(
        state, 7, std::get<AcceptedEvent>(first.outcome).order_id));

    const auto duplicate =
        MatchingEngine::addOrder(state, makeCommand(7, 42), 2, 1001);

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

TEST(MatchingEngineTest, RemoveOrder_DifferentTrader_DoesNotRemoveOrder) {
    MatchingState state = makeStateWithSymbols();
    const auto first =
        MatchingEngine::addOrder(state, makeCommand(7, 42), 1, 1000);
    ASSERT_TRUE(std::holds_alternative<AcceptedEvent>(first.outcome));
    const OrderId order_id = std::get<AcceptedEvent>(first.outcome).order_id;

    EXPECT_FALSE(MatchingEngine::removeOrder(state, 8, order_id));
    EXPECT_TRUE(MatchingEngine::removeOrder(state, 7, order_id));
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
    EXPECT_FALSE(MatchingEngine::removeOrder(state, 10, sell_id));
    EXPECT_FALSE(MatchingEngine::removeOrder(state, 20, buy_id));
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

    ASSERT_TRUE(MatchingEngine::removeOrder(state, 1, sell1_id));
    const auto second_remaining = state.bestOrder(1, Side::sell);
    ASSERT_TRUE(second_remaining.has_value());
    EXPECT_EQ(second_remaining->order.order_id, sell3_id);
    EXPECT_EQ(second_remaining->remaining_quantity, 5);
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

}  // namespace
}  // namespace stock_exchange::matching_core

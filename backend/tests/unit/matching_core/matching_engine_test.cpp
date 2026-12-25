#include <gtest/gtest.h>

#include <stock_exchange/matching_core/matching_engine.hpp>

namespace stock_exchange::matching_core {
namespace {

AddOrderCommand makeCommand(TraderId trader_id,
                            ClientOrderId client_order_id,
                            SymbolId symbol = 1) {
    return AddOrderCommand{
        .trader_id = trader_id,
        .client_order_id = client_order_id,
        .symbol = symbol,
        .side = Side::buy,
        .type = OrderType::limit,
        .price = 100,
        .quantity = 10,
        .sequence = 1,
    };
}

TEST(MatchingEngineTest, AddOrderGeneratesIncreasingOrderIds) {
    MatchingState state;

    const auto first_order_id = MatchingEngine::addOrder(state, makeCommand(7, 42));
    const auto second_order_id =
        MatchingEngine::addOrder(state, makeCommand(7, 43, 2));

    ASSERT_TRUE(first_order_id.has_value());
    ASSERT_TRUE(second_order_id.has_value());
    EXPECT_EQ(*first_order_id, 1);
    EXPECT_EQ(*second_order_id, 2);
}

TEST(MatchingEngineTest,
     AddOrderWithSameTraderAndClientOrderIdAfterReconnectRejectsReuse) {
    MatchingState state;
    ASSERT_TRUE(MatchingEngine::addOrder(state, makeCommand(7, 42)).has_value());

    const auto duplicate_result =
        MatchingEngine::addOrder(state, makeCommand(7, 42));

    ASSERT_FALSE(duplicate_result.has_value());
    EXPECT_EQ(duplicate_result.error(),
              AddOrderError::duplicate_client_order_id);
}

TEST(MatchingEngineTest,
     AddOrderWithSameTraderAndClientOrderIdOnAnotherSymbolRejectsReuse) {
    MatchingState state;
    ASSERT_TRUE(
        MatchingEngine::addOrder(state, makeCommand(7, 42, 1)).has_value());

    const auto duplicate_result =
        MatchingEngine::addOrder(state, makeCommand(7, 42, 2));

    ASSERT_FALSE(duplicate_result.has_value());
    EXPECT_EQ(duplicate_result.error(),
              AddOrderError::duplicate_client_order_id);
}

TEST(MatchingEngineTest,
     AddOrderWithSameTraderAndClientOrderIdAfterRemovalRejectsReuse) {
    MatchingState state;
    const auto order_id = MatchingEngine::addOrder(state, makeCommand(7, 42));
    ASSERT_TRUE(order_id.has_value());
    ASSERT_TRUE(MatchingEngine::removeOrder(state, 7, *order_id));

    const auto duplicate_result =
        MatchingEngine::addOrder(state, makeCommand(7, 42));

    ASSERT_FALSE(duplicate_result.has_value());
    EXPECT_EQ(duplicate_result.error(),
              AddOrderError::duplicate_client_order_id);
}

TEST(MatchingEngineTest, RemoveOrderWithDifferentTraderDoesNotRemoveOrder) {
    MatchingState state;
    const auto order_id = MatchingEngine::addOrder(state, makeCommand(7, 42));
    ASSERT_TRUE(order_id.has_value());

    EXPECT_FALSE(MatchingEngine::removeOrder(state, 8, *order_id));
    EXPECT_TRUE(MatchingEngine::removeOrder(state, 7, *order_id));
}

TEST(MatchingEngineTest, AddOrdersWithSameClientOrderIdFromDifferentTradersAddsBoth) {
    MatchingState state;

    const auto first_order_id =
        MatchingEngine::addOrder(state, makeCommand(7, 42));
    const auto second_order_id =
        MatchingEngine::addOrder(state, makeCommand(8, 42));

    ASSERT_TRUE(first_order_id.has_value());
    ASSERT_TRUE(second_order_id.has_value());
    EXPECT_NE(*first_order_id, *second_order_id);
}

}  // namespace
}  // namespace stock_exchange::matching_core

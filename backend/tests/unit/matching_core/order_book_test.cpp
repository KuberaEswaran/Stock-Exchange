#include <gtest/gtest.h>

#include <limits>

#include <stock_exchange/matching_core/order_book.hpp>

namespace stock_exchange::matching_core {
namespace {

Order makeOrder(OrderId order_id,
                TraderId trader_id,
                ClientOrderId client_order_id,
                Side side = Side::buy,
                PriceTicks price = 100,
                Quantity quantity = 10,
                SeqNo sequence = 1) {
    return Order{
        .symbol = 1,
        .trader_id = trader_id,
        .order_id = order_id,
        .client_order_id = client_order_id,
        .side = side,
        .type = OrderType::limit,
        .price = price,
        .quantity = quantity,
        .sequence = sequence,
    };
}

TEST(OrderBookTest, AddOrderWithUniqueOrderIdAddsOrder) {
    OrderBook order_book;

    EXPECT_TRUE(order_book.addOrder(makeOrder(1, 7, 42)));
}

TEST(OrderBookTest, AddOrder_DuplicateOrderId_ReturnsFalse) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 42, Side::buy, 100, 10, 1)));

    EXPECT_FALSE(order_book.addOrder(makeOrder(1, 8, 43, Side::sell, 101, 5, 2)));
}

TEST(OrderBookTest, AddOrder_ZeroQuantity_ReturnsFalse) {
    OrderBook order_book;

    EXPECT_FALSE(order_book.addOrder(makeOrder(1, 7, 42, Side::buy, 100, 0, 1)));
    EXPECT_FALSE(order_book.bestOrder(Side::buy).has_value());
}

TEST(OrderBookTest, AddOrder_NewOrder_InitializesRemainingQuantity) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 42, Side::buy, 100, 25, 1)));

    const auto best = order_book.bestOrder(Side::buy);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.order_id, 1);
    EXPECT_EQ(best->order.quantity, 25);
    EXPECT_EQ(best->remaining_quantity, 25);
}

TEST(OrderBookTest, BestOrder_EmptyBook_ReturnsNullopt) {
    const OrderBook order_book;

    EXPECT_FALSE(order_book.bestOrder(Side::buy).has_value());
    EXPECT_FALSE(order_book.bestOrder(Side::sell).has_value());
}

TEST(OrderBookTest, BestOrder_MultipleBidLevels_ReturnsHighestPrice) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::buy, 99, 10, 1)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(2, 7, 2, Side::buy, 101, 5, 2)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(3, 7, 3, Side::buy, 100, 7, 3)));

    const auto best = order_book.bestOrder(Side::buy);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.order_id, 2);
    EXPECT_EQ(best->order.price, 101);
}

TEST(OrderBookTest, BestOrder_MultipleAskLevels_ReturnsLowestPrice) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::sell, 102, 10, 1)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(2, 7, 2, Side::sell, 99, 5, 2)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(3, 7, 3, Side::sell, 100, 7, 3)));

    const auto best = order_book.bestOrder(Side::sell);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.order_id, 2);
    EXPECT_EQ(best->order.price, 99);
}

TEST(OrderBookTest, BestOrder_SamePriceLevel_ReturnsEarliestOrder) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::sell, 100, 10, 1)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(2, 8, 2, Side::sell, 100, 5, 2)));

    const auto best = order_book.bestOrder(Side::sell);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.order_id, 1);
    EXPECT_EQ(best->order.sequence, 1);
}

TEST(OrderBookTest, RemoveOrderWithActiveOrderIdRemovesOrder) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 42)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(2, 7, 43)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(3, 7, 44)));

    EXPECT_TRUE(order_book.removeOrder(2));
    EXPECT_TRUE(order_book.removeOrder(1));
    EXPECT_TRUE(order_book.removeOrder(3));
    EXPECT_FALSE(order_book.removeOrder(1));
}

TEST(OrderBookTest, RemoveOrder_MissingOrderId_ReturnsFalse) {
    OrderBook order_book;

    EXPECT_FALSE(order_book.removeOrder(999));
}

TEST(OrderBookTest, RemoveOrder_HeadOrderAtLevel_AdvancesBestOrderInFifoOrder) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::sell, 100, 10, 1)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(2, 7, 2, Side::sell, 100, 5, 2)));

    ASSERT_TRUE(order_book.removeOrder(1));

    const auto best = order_book.bestOrder(Side::sell);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.order_id, 2);
    EXPECT_EQ(best->remaining_quantity, 5);
}

TEST(OrderBookTest, RemoveOrder_OnlyOrderAtLevel_AdvancesBestOrderToNextLevel) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::buy, 101, 10, 1)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(2, 7, 2, Side::buy, 100, 5, 2)));

    ASSERT_TRUE(order_book.removeOrder(1));

    const auto best = order_book.bestOrder(Side::buy);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.order_id, 2);
    EXPECT_EQ(best->order.price, 100);
}

TEST(OrderBookTest, RemoveOrder_MiddleOrderAtLevel_PreservesRemainingFifoOrder) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::sell, 100, 10, 1)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(2, 7, 2, Side::sell, 100, 5, 2)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(3, 7, 3, Side::sell, 100, 8, 3)));

    ASSERT_TRUE(order_book.removeOrder(2));
    ASSERT_TRUE(order_book.removeOrder(1));

    const auto best = order_book.bestOrder(Side::sell);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.order_id, 3);
    EXPECT_EQ(best->remaining_quantity, 8);
}

TEST(OrderBookTest, RemoveOrder_TailOrderAtLevel_PreservesHeadAndAllowsSubsequentAppend) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::sell, 100, 10, 1)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(2, 7, 2, Side::sell, 100, 5, 2)));

    ASSERT_TRUE(order_book.removeOrder(2));
    ASSERT_TRUE(order_book.addOrder(makeOrder(3, 7, 3, Side::sell, 100, 7, 3)));
    ASSERT_TRUE(order_book.removeOrder(1));

    const auto best = order_book.bestOrder(Side::sell);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.order_id, 3);
    EXPECT_EQ(best->remaining_quantity, 7);
}

TEST(OrderBookTest, ApplyFill_PartialFill_DecrementsQuantityAndKeepsPosition) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::sell, 100, 10, 1)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(2, 8, 2, Side::sell, 100, 5, 2)));

    EXPECT_TRUE(order_book.applyFill(1, 4));

    const auto best = order_book.bestOrder(Side::sell);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.order_id, 1);
    EXPECT_EQ(best->order.quantity, 10);
    EXPECT_EQ(best->remaining_quantity, 6);
}

TEST(OrderBookTest, ApplyFill_FullFill_RemovesOrderAndAdvancesBestOrder) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::sell, 100, 10, 1)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(2, 8, 2, Side::sell, 100, 5, 2)));

    EXPECT_TRUE(order_book.applyFill(1, 10));

    const auto best = order_book.bestOrder(Side::sell);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.order_id, 2);
    EXPECT_EQ(best->remaining_quantity, 5);
    EXPECT_FALSE(order_book.removeOrder(1));
}

TEST(OrderBookTest, ApplyFill_FullFillOfLastOrderAtLevel_AdvancesToNextPriceLevel) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::sell, 99, 5, 1)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(2, 8, 2, Side::sell, 100, 10, 2)));

    EXPECT_TRUE(order_book.applyFill(1, 5));

    const auto best = order_book.bestOrder(Side::sell);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.order_id, 2);
    EXPECT_EQ(best->order.price, 100);
}

TEST(OrderBookTest, ApplyFill_FillExceedsRemaining_ReturnsFalseAndLeavesOrderUnchanged) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::buy, 100, 10, 1)));

    EXPECT_FALSE(order_book.applyFill(1, 11));

    const auto best = order_book.bestOrder(Side::buy);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->remaining_quantity, 10);
}

TEST(OrderBookTest, ApplyFill_ZeroFill_ReturnsFalseAndLeavesOrderUnchanged) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::buy, 100, 10, 1)));

    EXPECT_FALSE(order_book.applyFill(1, 0));

    const auto best = order_book.bestOrder(Side::buy);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->remaining_quantity, 10);
}

TEST(OrderBookTest, ApplyFill_MissingOrderId_ReturnsFalse) {
    OrderBook order_book;

    EXPECT_FALSE(order_book.applyFill(999, 1));
}

TEST(OrderBookTest, ApplyFill_MaxQuantity_SupportsPartialAndExactFill) {
    OrderBook order_book;
    constexpr Quantity max_qty = std::numeric_limits<Quantity>::max();
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::sell, 100, max_qty, 1)));

    EXPECT_TRUE(order_book.applyFill(1, 1));
    const auto best_after_partial = order_book.bestOrder(Side::sell);
    ASSERT_TRUE(best_after_partial.has_value());
    EXPECT_EQ(best_after_partial->remaining_quantity, max_qty - 1);

    EXPECT_FALSE(order_book.applyFill(1, max_qty));
    EXPECT_TRUE(order_book.applyFill(1, max_qty - 1));
    EXPECT_FALSE(order_book.bestOrder(Side::sell).has_value());
}

TEST(OrderBookTest, AddOrder_WithRemainingQuantity_PreservesOriginalQuantity) {
    OrderBook order_book;

    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::buy, 100, 10, 1), 6));

    const auto best = order_book.bestOrder(Side::buy);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.quantity, 10);
    EXPECT_EQ(best->remaining_quantity, 6);
}

TEST(OrderBookTest, AddOrder_WithZeroRemainingQuantity_ReturnsFalse) {
    OrderBook order_book;

    EXPECT_FALSE(order_book.addOrder(makeOrder(1, 7, 1, Side::buy, 100, 10, 1), 0));
    EXPECT_FALSE(order_book.bestOrder(Side::buy).has_value());
}

TEST(OrderBookTest, AddOrder_WithRemainingGreaterThanOriginal_ReturnsFalse) {
    OrderBook order_book;

    EXPECT_FALSE(order_book.addOrder(makeOrder(1, 7, 1, Side::buy, 100, 10, 1), 11));
    EXPECT_FALSE(order_book.bestOrder(Side::buy).has_value());
}

TEST(OrderBookTest, FindOrder_ActiveAndMissingOrders_ReturnsCopyOrNullopt) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::buy, 100, 10, 1), 6));

    const auto found = order_book.findOrder(1);
    ASSERT_TRUE(found.has_value());
    EXPECT_EQ(found->order.order_id, 1);
    EXPECT_EQ(found->order.quantity, 10);
    EXPECT_EQ(found->remaining_quantity, 6);
    EXPECT_FALSE(order_book.findOrder(999).has_value());
}

TEST(OrderBookTest, AmendOrderQuantity_ValidShrink_UpdatesInPlaceAndKeepsFifoPosition) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::buy, 100, 10, 1), 8));
    ASSERT_TRUE(order_book.addOrder(makeOrder(2, 8, 2, Side::buy, 100, 5, 2)));

    ASSERT_TRUE(order_book.amendOrderQuantity(1, 7, 5));

    const auto best = order_book.bestOrder(Side::buy);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.order_id, 1);
    EXPECT_EQ(best->order.quantity, 7);
    EXPECT_EQ(best->remaining_quantity, 5);
}

TEST(OrderBookTest, AmendOrderQuantity_InvalidInputs_ReturnsFalseWithoutChangingOrder) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::buy, 100, 10, 1), 6));

    EXPECT_FALSE(order_book.amendOrderQuantity(999, 5, 5));
    EXPECT_FALSE(order_book.amendOrderQuantity(1, 0, 5));
    EXPECT_FALSE(order_book.amendOrderQuantity(1, 5, 0));
    EXPECT_FALSE(order_book.amendOrderQuantity(1, 5, 6));
    EXPECT_FALSE(order_book.amendOrderQuantity(1, 11, 6));
    EXPECT_FALSE(order_book.amendOrderQuantity(1, 10, 7));

    const auto unchanged = order_book.findOrder(1);
    ASSERT_TRUE(unchanged.has_value());
    EXPECT_EQ(unchanged->order.quantity, 10);
    EXPECT_EQ(unchanged->remaining_quantity, 6);
}

}  // namespace
}  // namespace stock_exchange::matching_core

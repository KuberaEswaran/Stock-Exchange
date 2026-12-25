#include <gtest/gtest.h>

#include <stock_exchange/matching_core/order_book.hpp>

namespace stock_exchange::matching_core {
namespace {

Order makeOrder(OrderId order_id,
                TraderId trader_id,
                ClientOrderId client_order_id,
                Side side = Side::buy,
                PriceTicks price = 100,
                Quantity quantity = 10) {
    return Order{
        .symbol = 1,
        .trader_id = trader_id,
        .order_id = order_id,
        .client_order_id = client_order_id,
        .side = side,
        .type = OrderType::limit,
        .price = price,
        .quantity = quantity,
        .sequence = 1,
    };
}

TEST(OrderBookTest, AddOrderWithUniqueOrderIdAddsOrder) {
    OrderBook order_book;

    EXPECT_TRUE(order_book.addOrder(makeOrder(1, 7, 42)));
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

}  // namespace
}  // namespace stock_exchange::matching_core

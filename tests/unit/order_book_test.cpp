#include <gtest/gtest.h>

#include <stock_exchange/matching_core/order_book.hpp>

namespace stock_exchange::matching_core {
namespace {

Order makeOrder(SessionId session,
                ClientOrderId client_order_id,
                Side side = Side::buy,
                PriceTicks price = 100,
                Quantity quantity = 10) {
    return Order{
        .symbol = 1,
        .session = session,
        .client_order_id = client_order_id,
        .side = side,
        .type = OrderType::limit,
        .price = price,
        .quantity = quantity,
        .sequence = 1,
    };
}

TEST(OrderBookTest, AddOrderWithNewOrderKeyAddsOrder) {
    OrderBook order_book;

    const AddOrderResult result = order_book.addOrder(makeOrder(7, 42));

    EXPECT_EQ(result, AddOrderResult::added);
}

TEST(OrderBookTest, AddOrderWithDuplicateSessionAndClientOrderIdRejectsOrder) {
    OrderBook order_book;
    const Order first_order = makeOrder(7, 42);
    const Order duplicate_order = makeOrder(7, 42, Side::sell, 101, 5);

    ASSERT_EQ(order_book.addOrder(first_order), AddOrderResult::added);

    EXPECT_EQ(order_book.addOrder(duplicate_order),
              AddOrderResult::duplicate_order);
}

TEST(OrderBookTest, AddOrdersWithDifferentSessionsOrClientOrderIdsAddsBothOrders) {
    OrderBook order_book;

    EXPECT_EQ(order_book.addOrder(makeOrder(7, 42)), AddOrderResult::added);
    EXPECT_EQ(order_book.addOrder(makeOrder(8, 42)), AddOrderResult::added);
    EXPECT_EQ(order_book.addOrder(makeOrder(7, 43)), AddOrderResult::added);
}

}  // namespace
}  // namespace stock_exchange::matching_core

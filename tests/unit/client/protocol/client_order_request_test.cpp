#include <gtest/gtest.h>

#include <stock_exchange/client/protocol/order_request.hpp>

namespace stock_exchange::client {
namespace {

TEST(ClientOrderRequestTest, ParseSideWithBuyReturnsBuy) {
    const auto side = parseSide("buy");

    ASSERT_TRUE(side.has_value());
    EXPECT_EQ(*side, matching_core::Side::buy);
}

TEST(ClientOrderRequestTest, ParseSideWithSellReturnsSell) {
    const auto side = parseSide("sell");

    ASSERT_TRUE(side.has_value());
    EXPECT_EQ(*side, matching_core::Side::sell);
}

TEST(ClientOrderRequestTest, ParseSideWithUnknownValueRejectsSide) {
    EXPECT_FALSE(parseSide("hold").has_value());
}

TEST(ClientOrderRequestTest, OrderRequestStoresClientOrderFields) {
    const OrderRequest request{
        .side = matching_core::Side::buy,
        .symbol = 1,
        .price = 100,
        .quantity = 10,
        .client_order_id = 42,
    };

    EXPECT_EQ(request.side, matching_core::Side::buy);
    EXPECT_EQ(request.symbol, 1);
    EXPECT_EQ(request.price, 100);
    EXPECT_EQ(request.quantity, 10);
    EXPECT_EQ(request.client_order_id, 42);
}

}  // namespace
}  // namespace stock_exchange::client

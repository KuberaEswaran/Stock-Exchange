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

TEST(ClientOrderRequestTest, ParseTickerNormalizesLowercase) {
    const auto ticker = parseTicker("aapl");

    ASSERT_TRUE(ticker.has_value());
    EXPECT_EQ(*ticker, "AAPL");
}

TEST(ClientOrderRequestTest, ParseTickerWithEmptyValueRejectsTicker) {
    EXPECT_FALSE(parseTicker("").has_value());
}

TEST(ClientOrderRequestTest, ParseTickerWithMoreThanFourCharactersRejectsTicker) {
    EXPECT_FALSE(parseTicker("ABCDE").has_value());
}

TEST(ClientOrderRequestTest, ParseTickerWithPunctuationRejectsTicker) {
    EXPECT_FALSE(parseTicker("BRK.B").has_value());
}

TEST(ClientOrderRequestTest, ParseTickerWithNonAsciiRejectsTicker) {
    EXPECT_FALSE(parseTicker("\xC3\x89").has_value());
}

TEST(ClientOrderRequestTest, OrderRequestStoresClientOrderFields) {
    const OrderRequest request{
        .side = matching_core::Side::buy,
        .ticker = "AAPL",
        .price = 100,
        .quantity = 10,
        .client_order_id = 42,
    };

    EXPECT_EQ(request.side, matching_core::Side::buy);
    EXPECT_EQ(request.ticker, "AAPL");
    EXPECT_EQ(request.price, 100);
    EXPECT_EQ(request.quantity, 10);
    EXPECT_EQ(request.client_order_id, 42);
}

}  // namespace
}  // namespace stock_exchange::client

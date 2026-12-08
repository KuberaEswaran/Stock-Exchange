#include <gtest/gtest.h>

#include <stdexcept>
#include <sstream>

#include <stock_exchange/client/cli/order_input_reader.hpp>

namespace stock_exchange::client {
namespace {

TEST(OrderInputReaderTest, GetInputWithBuyOrderReturnsOrderRequest) {
    std::istringstream input{"buy aapl 100 10 42"};
    std::ostringstream output;
    OrderInputReader reader{input, output};

    const OrderRequest request = reader.getInput();

    EXPECT_EQ(request.side, matching_core::Side::buy);
    EXPECT_EQ(request.ticker, "AAPL");
    EXPECT_EQ(request.price, 100);
    EXPECT_EQ(request.quantity, 10);
    EXPECT_EQ(request.client_order_id, 42);
}

TEST(OrderInputReaderTest, GetInputWithSellOrderReturnsOrderRequest) {
    std::istringstream input{"sell MSFT 105 5 7"};
    std::ostringstream output;
    OrderInputReader reader{input, output};

    const OrderRequest request = reader.getInput();

    EXPECT_EQ(request.side, matching_core::Side::sell);
    EXPECT_EQ(request.ticker, "MSFT");
    EXPECT_EQ(request.price, 105);
    EXPECT_EQ(request.quantity, 5);
    EXPECT_EQ(request.client_order_id, 7);
}

TEST(OrderInputReaderTest, GetInputWithInvalidSideThrowsError) {
    std::istringstream input{"hold AAPL 100 10 42"};
    std::ostringstream output;
    OrderInputReader reader{input, output};

    EXPECT_THROW(reader.getInput(), std::invalid_argument);
}

TEST(OrderInputReaderTest, GetInputWithInvalidTickerThrowsError) {
    std::istringstream input{"buy AAPL! 100 10 42"};
    std::ostringstream output;
    OrderInputReader reader{input, output};

    EXPECT_THROW(reader.getInput(), std::invalid_argument);
}

TEST(OrderInputReaderTest, GetInputDisplaysOrderPrompt) {
    std::istringstream input{"buy AAPL 100 10 42"};
    std::ostringstream output;
    OrderInputReader reader{input, output};

    reader.getInput();

    EXPECT_NE(output.str().find("Stock Exchange"), std::string::npos);
    EXPECT_NE(output.str().find("Order>"), std::string::npos);
}

}  // namespace
}  // namespace stock_exchange::client

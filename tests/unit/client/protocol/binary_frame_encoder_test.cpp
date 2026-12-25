#include <gtest/gtest.h>

#include <stdexcept>

#include <stock_exchange/client/protocol/binary_frame_encoder.hpp>

namespace stock_exchange::client {
namespace {

TEST(BinaryFrameEncoderTest, EncodeBuyOrderProducesExpectedTickerFrame) {
    const OrderRequest order_request{
        .side = matching_core::Side::buy,
        .ticker = "AAPL",
        .price = 0x0807060504030201,
        .quantity = 0x1112131415161718,
        .client_order_id = 0x2122232425262728,
    };

    const BinaryFrame binary_frame =
        BinaryFrameEncoder{}.encode(order_request);

    const BinaryFrame expected{
        0, 39,
        1, 1,
        0, 0, 0, 0, 0, 0, 0, 0,
        0,
        0x41, 0x41, 0x50, 0x4C,
        8, 7, 6, 5, 4, 3, 2, 1,
        0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18,
        0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28,
    };

    EXPECT_EQ(binary_frame, expected);
}

TEST(BinaryFrameEncoderTest, EncodeShortTickerPadsWithTrailingZeroBytes) {
    const OrderRequest order_request{
        .side = matching_core::Side::buy,
        .ticker = "ABC",
        .price = 1,
        .quantity = 1,
        .client_order_id = 1,
    };

    const BinaryFrame binary_frame =
        BinaryFrameEncoder{}.encode(order_request);

    EXPECT_EQ(BinaryFrame(binary_frame.begin() + 13, binary_frame.begin() + 17),
              (BinaryFrame{0x41, 0x42, 0x43, 0x00}));
    EXPECT_EQ(binary_frame.size(), 41);
}

TEST(BinaryFrameEncoderTest, EncodeInvalidTickerThrowsInvalidArgument) {
    const OrderRequest order_request{
        .side = matching_core::Side::buy,
        .ticker = "A$",
        .price = 1,
        .quantity = 1,
        .client_order_id = 1,
    };

    EXPECT_THROW(BinaryFrameEncoder{}.encode(order_request),
                 std::invalid_argument);
}

}  // namespace
}  // namespace stock_exchange::client

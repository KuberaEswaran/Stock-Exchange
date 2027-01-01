#include <gtest/gtest.h>

#include <stock_exchange/client/protocol/binary_frame_encoder.hpp>

namespace stock_exchange::client {
namespace {

TEST(BinaryFrameEncoderTest, EncodeBuyOrderProducesExpectedTickerFrame) {
    const OrderRequest order_request{
        .trader_id = 1,
        .side = matching_core::Side::buy,
        .ticker = "AAPL",
        .price = 0x0807060504030201,
        .quantity = 0x1112131415161718,
        .client_order_id = 0x2122232425262728,
    };

    const BinaryFrame binary_frame =
        BinaryFrameEncoder{}.encode(order_request);

    const BinaryFrame expected{
        0, 47,
        1, 1,
        0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 1,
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
        .trader_id = 7,
        .side = matching_core::Side::buy,
        .ticker = "ABC",
        .price = 1,
        .quantity = 1,
        .client_order_id = 1,
    };

    const BinaryFrame binary_frame =
        BinaryFrameEncoder{}.encode(order_request);

    EXPECT_EQ(BinaryFrame(binary_frame.begin() + 21, binary_frame.begin() + 25),
              (BinaryFrame{0x41, 0x42, 0x43, 0x00}));
    EXPECT_EQ(binary_frame.size(), 49);
}

TEST(BinaryFrameEncoderTest, EncodeDifferentTraderIdsProducesDifferentBytes) {
    const BinaryFrameEncoder encoder;
    const BinaryFrame first = encoder.encode(OrderRequest{
        .trader_id = 1,
        .side = matching_core::Side::buy,
        .ticker = "AAPL",
        .price = 100,
        .quantity = 10,
        .client_order_id = 42,
    });
    const BinaryFrame second = encoder.encode(OrderRequest{
        .trader_id = 0x0102030405060708,
        .side = matching_core::Side::buy,
        .ticker = "AAPL",
        .price = 100,
        .quantity = 10,
        .client_order_id = 42,
    });

    EXPECT_EQ(BinaryFrame(first.begin() + 12, first.begin() + 20),
              (BinaryFrame{0, 0, 0, 0, 0, 0, 0, 1}));
    EXPECT_EQ(BinaryFrame(second.begin() + 12, second.begin() + 20),
              (BinaryFrame{1, 2, 3, 4, 5, 6, 7, 8}));
}

}  // namespace
}  // namespace stock_exchange::client

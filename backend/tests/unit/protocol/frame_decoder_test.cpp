#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <random>
#include <vector>

#include <stock_exchange/protocol/frame_decoder.hpp>

namespace stock_exchange::protocol {
namespace {

constexpr std::array<std::uint8_t, 49> add_order_frame{
    0x00, 0x2F, 0x01, 0x01,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
    0x00, 0x41, 0x41, 0x50, 0x4C,
    0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01,
    0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18,
    0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28,
};

Frame make_frame_with_body_length(std::uint16_t body_length) {
    Frame frame(static_cast<std::size_t>(body_length) + 2);
    frame[0] = static_cast<std::uint8_t>(body_length >> 8U);
    frame[1] = static_cast<std::uint8_t>(body_length);
    if (frame.size() >= 12) {
        frame[2] = 1;
        frame[3] = 1;
        frame[10] = 0x12;
        frame[11] = 0x34;
    }
    return frame;
}

TEST(FrameDecoderTest, DecodeValidAddOrderFrameReturnsRequestFields) {
    const auto result = decodeAddOrder(add_order_frame);

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->client_msg_seq, 0);
    EXPECT_EQ(result->trader_id, 1);
    EXPECT_EQ(result->side, WireSide::buy);
    EXPECT_EQ(result->ticker, (std::array<std::uint8_t, 4>{'A', 'A', 'P', 'L'}));
    EXPECT_EQ(result->price_ticks, 0x0807060504030201);
    EXPECT_EQ(result->quantity, 0x1112131415161718);
    EXPECT_EQ(result->client_order_id, 0x2122232425262728);
}

TEST(FrameDecoderTest, DecodeMultipleTraderIdsPreservesIdentity) {
    auto frame = add_order_frame;
    const std::array<std::uint8_t, 8> trader_bytes{
        0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
    };
    for (std::size_t index = 0; index < trader_bytes.size(); ++index) {
        frame[12 + index] = trader_bytes[index];
    }

    const auto result = decodeAddOrder(frame);

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->trader_id, 0x0102030405060708);
}

TEST(FrameDecoderTest, DecodeNegativePriceAndZeroQuantityAsWireValues) {
    auto frame = add_order_frame;
    for (std::size_t index = 25; index < 33; ++index) {
        frame[index] = 0xFF;
    }
    for (std::size_t index = 33; index < 41; ++index) {
        frame[index] = 0;
    }

    const auto result = decodeAddOrder(frame);

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->price_ticks, -1);
    EXPECT_EQ(result->quantity, 0);
}

TEST(FrameDecoderTest, DecodeUnrecoverableBodyLengthsOmitsSequence) {
    for (const std::uint16_t body_length : {0, 9, 48}) {
        const Frame frame = make_frame_with_body_length(body_length);

        const auto result = decodeAddOrder(frame);

        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, DecodeErrorCode::invalid_frame_length);
        EXPECT_FALSE(result.error().client_msg_seq.has_value());
    }
}

TEST(FrameDecoderTest, DecodeAddOrderWithUnexpectedBodyLengthPreservesSequence) {
    const Frame frame = make_frame_with_body_length(39);

    const auto result = decodeAddOrder(frame);

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, DecodeErrorCode::invalid_payload_length);
    ASSERT_TRUE(result.error().client_msg_seq.has_value());
    EXPECT_EQ(*result.error().client_msg_seq, 0x1234);
}

TEST(FrameDecoderTest, DecodeFrameWithMismatchedPrefixPreservesSequence) {
    Frame frame(add_order_frame.begin(), add_order_frame.end() - 1);

    const auto result = decodeAddOrder(frame);

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, DecodeErrorCode::invalid_payload_length);
    ASSERT_TRUE(result.error().client_msg_seq.has_value());
    EXPECT_EQ(*result.error().client_msg_seq, 0);
}

TEST(FrameDecoderTest, DecodeUnsupportedMessageTypePreservesSequence) {
    auto frame = add_order_frame;
    frame[2] = 9;

    const auto result = decodeAddOrder(frame);

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, DecodeErrorCode::invalid_message_type);
    EXPECT_EQ(result.error().client_msg_seq, 0);
}

TEST(FrameDecoderTest, DecodeUnsupportedVersionPreservesSequence) {
    auto frame = add_order_frame;
    frame[3] = 2;

    const auto result = decodeAddOrder(frame);

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, DecodeErrorCode::unsupported_version);
    EXPECT_EQ(result.error().client_msg_seq, 0);
}

TEST(FrameDecoderTest, DecodeInvalidSidePreservesSequence) {
    auto frame = add_order_frame;
    frame[20] = 2;

    const auto result = decodeAddOrder(frame);

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, DecodeErrorCode::invalid_side);
    EXPECT_EQ(result.error().client_msg_seq, 0);
}

TEST(FrameDecoderTest, DecodeLowercaseTickerPreservesSequence) {
    auto frame = add_order_frame;
    frame[21] = 'a';

    const auto result = decodeAddOrder(frame);

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, DecodeErrorCode::invalid_ticker);
    EXPECT_EQ(result.error().client_msg_seq, 0);
}

TEST(FrameDecoderTest, DecodeTickerWithInvalidCharacterPreservesSequence) {
    auto frame = add_order_frame;
    frame[21] = '$';

    const auto result = decodeAddOrder(frame);

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, DecodeErrorCode::invalid_ticker);
    EXPECT_EQ(result.error().client_msg_seq, 0);
}

TEST(FrameDecoderTest, DecodeTickerWithNonTrailingPaddingPreservesSequence) {
    auto frame = add_order_frame;
    frame[21] = 0;
    frame[22] = 'A';

    const auto result = decodeAddOrder(frame);

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, DecodeErrorCode::invalid_ticker);
    EXPECT_EQ(result.error().client_msg_seq, 0);
}

TEST(FrameDecoderTest, DecodeRandomByteVectorsDoesNotThrow) {
    std::mt19937 random_engine{0x5EED};
    std::uniform_int_distribution<std::size_t> length_distribution{0, 64};
    std::uniform_int_distribution<unsigned int> byte_distribution{0, 255};

    for (int iteration = 0; iteration < 4096; ++iteration) {
        Frame frame(length_distribution(random_engine));
        for (auto& byte : frame) {
            byte = static_cast<std::uint8_t>(byte_distribution(random_engine));
        }

        EXPECT_NO_THROW(static_cast<void>(decodeAddOrder(frame)));
    }
}

}  // namespace
}  // namespace stock_exchange::protocol

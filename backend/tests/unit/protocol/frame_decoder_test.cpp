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
        EXPECT_NO_THROW(static_cast<void>(decodeRequest(frame)));
    }
}

TEST(FrameDecoderTest, DecodeValidCancelOrderMatchesGoldenVector) {
    constexpr std::array<std::uint8_t, 28> cancel_frame{
        0x00, 0x1A, 0x04, 0x01,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
    };

    const auto result = decodeRequest(cancel_frame);
    ASSERT_TRUE(result.has_value());
    ASSERT_TRUE(std::holds_alternative<WireCancelOrderRequest>(*result));
    const auto& cancel = std::get<WireCancelOrderRequest>(*result);
    EXPECT_EQ(cancel.client_msg_seq, 2);
    EXPECT_EQ(cancel.trader_id, 1);
    EXPECT_EQ(cancel.order_id, 1);
}

TEST(FrameDecoderTest, DecodeCancelOrderWithWrongPayloadLengthPreservesSequence) {
    Frame frame = make_frame_with_body_length(27);
    frame[2] = static_cast<std::uint8_t>(MessageType::cancel_order);

    const auto result = decodeRequest(frame);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, DecodeErrorCode::invalid_payload_length);
    EXPECT_EQ(result.error().client_msg_seq, 0x1234);
}

TEST(FrameDecoderTest, DecodeValidModifyOrderMatchesGoldenVector) {
    constexpr std::array<std::uint8_t, 49> modify_frame{
        0x00, 0x2F, 0x05, 0x01,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
        0x41, 0x41, 0x50, 0x4C,
        0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x64,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0A,
    };

    const auto result = decodeRequest(modify_frame);
    ASSERT_TRUE(result.has_value());
    ASSERT_TRUE(std::holds_alternative<WireModifyOrderRequest>(*result));
    const auto& modify = std::get<WireModifyOrderRequest>(*result);
    EXPECT_EQ(modify.client_msg_seq, 3);
    EXPECT_EQ(modify.trader_id, 1);
    EXPECT_EQ(modify.order_id, 1);
    EXPECT_EQ(modify.ticker, (TickerBytes{'A', 'A', 'P', 'L'}));
    EXPECT_EQ(modify.side, WireSide::buy);
    EXPECT_EQ(modify.new_price_ticks, 100);
    EXPECT_EQ(modify.new_total_quantity, 10);
}

TEST(FrameDecoderTest, DecodeModifyOrderWithInvalidTickerOrSideFails) {
    std::array<std::uint8_t, 49> bad_ticker{
        0x00, 0x2F, 0x05, 0x01,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x09,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
        'a',  'A',  'P',  'L',
        0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x64,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0A,
    };
    const auto ticker_result = decodeRequest(bad_ticker);
    ASSERT_FALSE(ticker_result.has_value());
    EXPECT_EQ(ticker_result.error().code, DecodeErrorCode::invalid_ticker);
    EXPECT_EQ(ticker_result.error().client_msg_seq, 9);

    bad_ticker[28] = 'A';
    bad_ticker[32] = 5;
    const auto side_result = decodeRequest(bad_ticker);
    ASSERT_FALSE(side_result.has_value());
    EXPECT_EQ(side_result.error().code, DecodeErrorCode::invalid_side);
    EXPECT_EQ(side_result.error().client_msg_seq, 9);
}

TEST(FrameDecoderTest, DecodeAddOrderRejectsCancelOrderFrameType) {
    constexpr std::array<std::uint8_t, 28> cancel_frame{
        0x00, 0x1A, 0x04, 0x01,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
    };
    const auto result = decodeAddOrder(cancel_frame);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, DecodeErrorCode::invalid_message_type);
    EXPECT_EQ(result.error().client_msg_seq, 2);
}

}  // namespace
}  // namespace stock_exchange::protocol

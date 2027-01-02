#include <gtest/gtest.h>

#include <array>
#include <cstdint>

#include <stock_exchange/protocol/frame_encoder.hpp>

namespace stock_exchange::protocol {
namespace {

TEST(FrameEncoderTest, EncodeAcceptedMatchesGoldenVector) {
    const Frame frame = encodeAccepted(AcceptedResponse{
        .ref_msg_seq = 0,
        .order_id = 1,
    });

    const Frame expected{
        0x00, 0x12, 0x02, 0x01,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
    };
    EXPECT_EQ(frame, expected);
}

TEST(FrameEncoderTest, EncodeAcceptedWritesSequenceAndOrderIdBigEndian) {
    const Frame frame = encodeAccepted(AcceptedResponse{
        .ref_msg_seq = 0x0807060504030201,
        .order_id = 0x1112131415161718,
    });
    ASSERT_EQ(frame.size(), 20);

    const std::array<std::uint8_t, 8> expected_sequence{
        8, 7, 6, 5, 4, 3, 2, 1,
    };
    const std::array<std::uint8_t, 8> actual_sequence{
        frame[4], frame[5], frame[6], frame[7],
        frame[8], frame[9], frame[10], frame[11],
    };
    const std::array<std::uint8_t, 8> expected_order_id{
        0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18,
    };
    const std::array<std::uint8_t, 8> actual_order_id{
        frame[12], frame[13], frame[14], frame[15],
        frame[16], frame[17], frame[18], frame[19],
    };
    EXPECT_EQ(actual_sequence, expected_sequence);
    EXPECT_EQ(actual_order_id, expected_order_id);
}

TEST(FrameEncoderTest, EncodeRejectedMatchesGoldenVector) {
    const Frame frame = encodeRejected(RejectedResponse{
        .ref_msg_seq = 0,
        .reason = RejectionReason::unknown_symbol,
    });

    const Frame expected{
        0x00, 0x0B, 0x03, 0x01,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x02,
    };
    EXPECT_EQ(frame, expected);
}

TEST(FrameEncoderTest, EncodeRejectedWritesEachRejectionReason) {
    const std::array<RejectionReason, 14> reasons{
        RejectionReason::malformed_request,
        RejectionReason::unknown_symbol,
        RejectionReason::invalid_price,
        RejectionReason::invalid_quantity,
        RejectionReason::duplicate_order,
        RejectionReason::unsupported_order_type,
        RejectionReason::order_not_found,
        RejectionReason::wrong_owner,
        RejectionReason::order_not_open,
        RejectionReason::cannot_change_symbol,
        RejectionReason::cannot_change_side,
        RejectionReason::order_id_exhausted,
        RejectionReason::order_id_collision,
        RejectionReason::journal_write_failed,
    };

    for (std::size_t index = 0; index < reasons.size(); ++index) {
        const Frame frame = encodeRejected(
            RejectedResponse{.ref_msg_seq = 0, .reason = reasons[index]});
        ASSERT_EQ(frame.size(), 13);
        EXPECT_EQ(frame.back(), static_cast<std::uint8_t>(index + 1));
    }
}

TEST(FrameEncoderTest, EncodeCancelledMatchesGoldenVector) {
    const Frame frame = encodeCancelled(CancelledResponse{
        .ref_msg_seq = 2,
        .order_id = 1,
        .client_order_id = 42,
        .ticker = {'A', 'A', 'P', 'L'},
        .cancelled_quantity = 5,
    });

    const Frame expected{
        0x00, 0x26, 0x06, 0x01,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x2A,
        0x41, 0x41, 0x50, 0x4C,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05,
    };
    EXPECT_EQ(frame, expected);
}

TEST(FrameEncoderTest, EncodeModifiedMatchesGoldenVector) {
    const Frame frame = encodeModified(ModifiedResponse{
        .ref_msg_seq = 3,
        .order_id = 1,
        .client_order_id = 42,
        .ticker = {'A', 'A', 'P', 'L'},
        .new_price_ticks = 100,
        .new_total_quantity = 10,
        .open_quantity = 7,
    });

    const Frame expected{
        0x00, 0x36, 0x07, 0x01,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x2A,
        0x41, 0x41, 0x50, 0x4C,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x64,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0A,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x07,
    };
    EXPECT_EQ(frame, expected);
}

TEST(FrameEncoderTest, EncodeTradeReportMatchesGoldenVector) {
    const Frame frame = encodeTradeReport(TradeReportResponse{
        .ref_msg_seq = 0,
        .order_id = 1,
        .side = WireSide::buy,
        .ticker = {'A', 'A', 'P', 'L'},
        .price_ticks = 100,
        .quantity = 3,
        .sequence = 7,
    });

    const Frame expected{
        0x00, 0x2F, 0x08, 0x01,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
        0x00,
        0x41, 0x41, 0x50, 0x4C,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x64,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x07,
    };
    EXPECT_EQ(frame, expected);
}

}  // namespace
}  // namespace stock_exchange::protocol

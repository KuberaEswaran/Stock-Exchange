#include <gtest/gtest.h>

#include <array>
#include <cstdint>

#include <stock_exchange/protocol/frame_encoder.hpp>

namespace stock_exchange::protocol {
namespace {

TEST(FrameEncoderTest, EncodeAcceptedMatchesGoldenVector) {
    const Frame frame = encodeAccepted(AcceptedResponse{.ref_msg_seq = 0});

    const Frame expected{
        0x00, 0x0A, 0x02, 0x01,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    EXPECT_EQ(frame, expected);
}

TEST(FrameEncoderTest, EncodeAcceptedWritesSequenceBigEndian) {
    const Frame frame = encodeAccepted(
        AcceptedResponse{.ref_msg_seq = 0x0807060504030201});
    ASSERT_EQ(frame.size(), 12);

    const std::array<std::uint8_t, 8> expected_sequence{
        8, 7, 6, 5, 4, 3, 2, 1,
    };
    const std::array<std::uint8_t, 8> actual_sequence{
        frame[4], frame[5], frame[6], frame[7],
        frame[8], frame[9], frame[10], frame[11],
    };
    EXPECT_EQ(actual_sequence, expected_sequence);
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
    const std::array<RejectionReason, 5> reasons{
        RejectionReason::malformed_request,
        RejectionReason::unknown_symbol,
        RejectionReason::invalid_price,
        RejectionReason::invalid_quantity,
        RejectionReason::duplicate_order,
    };

    for (std::size_t index = 0; index < reasons.size(); ++index) {
        const Frame frame = encodeRejected(
            RejectedResponse{.ref_msg_seq = 0, .reason = reasons[index]});
        ASSERT_EQ(frame.size(), 13);
        EXPECT_EQ(frame.back(), static_cast<std::uint8_t>(index + 1));
    }
}

}  // namespace
}  // namespace stock_exchange::protocol

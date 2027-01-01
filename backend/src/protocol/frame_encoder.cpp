#include <stock_exchange/protocol/frame_encoder.hpp>

#include <cstddef>
#include <cstdint>

namespace stock_exchange::protocol {
namespace {

constexpr std::size_t frame_header_size = 2;
constexpr std::size_t message_header_size = 10;
constexpr std::uint8_t protocol_version = 1;
constexpr std::uint8_t accepted_message_type = 2;
constexpr std::uint8_t rejected_message_type = 3;

void appendBigEndian(Frame& frame, std::uint64_t value,
                     std::size_t byte_count) {
    /* Appends the lowest byte_count bytes of value in big-endian order. */
    for (std::size_t index = 0; index < byte_count; ++index) {
        frame.push_back(
            static_cast<std::uint8_t>(
                value >> ((byte_count - index - 1) * 8U)));
    }
}

Frame makeResponseHeader(std::uint8_t message_type,
                         std::uint64_t ref_msg_seq,
                         std::uint16_t body_length) {
    /* Builds the length prefix and header shared by response frames. */
    Frame frame;
    frame.reserve(frame_header_size + body_length);
    appendBigEndian(frame, body_length, frame_header_size);
    appendBigEndian(frame, message_type, 1);
    appendBigEndian(frame, protocol_version, 1);
    appendBigEndian(frame, ref_msg_seq, sizeof(ref_msg_seq));
    return frame;
}

}  // namespace

Frame encodeAccepted(const AcceptedResponse& response) {
    /* Encodes a complete 20-byte revised v1 Accepted response frame. */

    // 1. Write the frame prefix and message header for an eight-byte OrderId
    constexpr std::uint16_t accepted_body_length =
        message_header_size + sizeof(response.order_id);
    Frame frame = makeResponseHeader(accepted_message_type,
                                     response.ref_msg_seq,
                                     accepted_body_length);

    // 2. Append the engine-generated OrderId in big-endian order
    appendBigEndian(frame, response.order_id, sizeof(response.order_id));
    return frame;
}

Frame encodeRejected(const RejectedResponse& response) {
    /* Encodes a complete 13-byte version 1 Rejected response frame. */

    // 1. Write the frame prefix and message header for a one-byte payload
    constexpr std::uint16_t rejected_body_length = message_header_size + 1;
    Frame frame = makeResponseHeader(rejected_message_type,
                                     response.ref_msg_seq,
                                     rejected_body_length);

    // 2. Append the rejection reason code byte
    frame.push_back(static_cast<std::uint8_t>(response.reason));
    return frame;
}

}  // namespace stock_exchange::protocol

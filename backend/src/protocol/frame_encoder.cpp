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

void append_big_endian(Frame& frame, std::uint64_t value,
                       std::size_t byte_count) {
    for (std::size_t index = 0; index < byte_count; ++index) {
        frame.push_back(
            static_cast<std::uint8_t>(
                value >> ((byte_count - index - 1) * 8U)));
    }
}

Frame make_response_header(std::uint8_t message_type,
                           std::uint64_t ref_msg_seq,
                           std::uint16_t body_length) {
    Frame frame;
    frame.reserve(frame_header_size + body_length);
    append_big_endian(frame, body_length, frame_header_size);
    append_big_endian(frame, message_type, 1);
    append_big_endian(frame, protocol_version, 1);
    append_big_endian(frame, ref_msg_seq, sizeof(ref_msg_seq));
    return frame;
}

}  // namespace

Frame encodeAccepted(const AcceptedResponse& response) {
    return make_response_header(accepted_message_type, response.ref_msg_seq,
                                message_header_size);
}

Frame encodeRejected(const RejectedResponse& response) {
    constexpr std::uint16_t rejected_body_length = message_header_size + 1;
    Frame frame = make_response_header(rejected_message_type,
                                       response.ref_msg_seq,
                                       rejected_body_length);
    frame.push_back(static_cast<std::uint8_t>(response.reason));
    return frame;
}

}  // namespace stock_exchange::protocol

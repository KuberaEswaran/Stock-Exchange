#include <stock_exchange/client/protocol/binary_frame_encoder.hpp>

namespace stock_exchange::client {
namespace {

// Message identification constants
constexpr std::uint8_t add_order_message_type = 1;
constexpr std::uint8_t protocol_version = 1;
constexpr std::uint64_t client_message_sequence = 0;

// Header sizes
constexpr std::size_t frame_header_size = 2;
constexpr std::size_t message_header_size = 10;

// Payload sizes
constexpr std::size_t order_payload_size = 8 + 1 + 4 + 8 + 8 + 8;

void appendUnsigned(BinaryFrame& binary_frame, std::uint64_t value,
                    std::size_t byte_count) {
    /* Appends the lowest byte_count bytes of value in big-endian order. */
    for (std::size_t index = 0; index < byte_count; ++index) {
        binary_frame.push_back(
            static_cast<std::uint8_t>(
                value >> ((byte_count - index - 1) * 8)));
    }
}

}  // namespace

BinaryFrame BinaryFrameEncoder::encode(
    const OrderRequest& order_request) const {
    /* Encodes a validated OrderRequest into a 49-byte revised v1 frame. */

    // 1. Write frame length prefix and message header
    const std::uint16_t frame_length = static_cast<std::uint16_t>(
        message_header_size + order_payload_size);

    BinaryFrame binary_frame;
    binary_frame.reserve(frame_header_size + frame_length);

    appendUnsigned(binary_frame, frame_length, 2);
    appendUnsigned(binary_frame, add_order_message_type, 1);
    appendUnsigned(binary_frame, protocol_version, 1);
    appendUnsigned(binary_frame, client_message_sequence, 8);

    // 2. Write AddOrder payload fields including TraderId
    appendUnsigned(binary_frame, order_request.trader_id, 8);
    appendUnsigned(binary_frame,
                   static_cast<std::uint8_t>(order_request.side), 1);
    for (std::size_t index = 0; index < 4; ++index) {
        const std::uint8_t ticker_byte =
            index < order_request.ticker.size()
                ? static_cast<std::uint8_t>(order_request.ticker[index])
                : 0;
        binary_frame.push_back(ticker_byte);
    }
    appendUnsigned(binary_frame,
                   static_cast<std::uint64_t>(order_request.price), 8);
    appendUnsigned(binary_frame, order_request.quantity, 8);
    appendUnsigned(binary_frame, order_request.client_order_id, 8);

    return binary_frame;
}

}  // namespace stock_exchange::client
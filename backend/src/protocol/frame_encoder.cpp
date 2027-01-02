#include <stock_exchange/protocol/frame_encoder.hpp>

#include <cstddef>
#include <cstdint>

#include "protocol_codec_internal.hpp"

namespace stock_exchange::protocol {
namespace {

using detail::BinaryWriter;

constexpr std::size_t frame_header_size = 2;
constexpr std::size_t message_header_size = 10;
constexpr std::uint8_t protocol_version = 1;

// --- Shared response header helper ---

Frame startResponseFrame(MessageType message_type,
                         std::uint64_t ref_msg_seq,
                         std::uint16_t payload_size) {
    /* Reserves capacity and writes the shared 12-byte response frame header. */
    const auto body_length =
        static_cast<std::uint16_t>(message_header_size + payload_size);
    Frame frame;
    frame.reserve(frame_header_size + body_length);
    BinaryWriter writer{frame};
    writer.write(body_length);
    writer.write(static_cast<std::uint8_t>(message_type));
    writer.write(protocol_version);
    writer.write(ref_msg_seq);
    return frame;
}

}  // namespace

// --- Encode flow ---

Frame encodeAccepted(const AcceptedResponse& response) {
    /* Encodes a 20-byte revised v1 Accepted response with engine OrderId. */
    Frame frame =
        startResponseFrame(MessageType::accepted, response.ref_msg_seq, 8);
    BinaryWriter writer{frame};
    writer.write(response.order_id);
    return frame;
}

Frame encodeRejected(const RejectedResponse& response) {
    /* Encodes a 13-byte revised v1 Rejected response with reason code. */
    Frame frame =
        startResponseFrame(MessageType::rejected, response.ref_msg_seq, 1);
    BinaryWriter writer{frame};
    writer.write(static_cast<std::uint8_t>(response.reason));
    return frame;
}

Frame encodeCancelled(const CancelledResponse& response) {
    /* Encodes a 40-byte revised v1 Cancelled response frame. */
    Frame frame =
        startResponseFrame(MessageType::cancelled, response.ref_msg_seq, 28);
    BinaryWriter writer{frame};
    writer.write(response.order_id);
    writer.write(response.client_order_id);
    writer.writeBytes(response.ticker);
    writer.write(response.cancelled_quantity);
    return frame;
}

Frame encodeModified(const ModifiedResponse& response) {
    /* Encodes a 56-byte revised v1 Modified response frame. */
    Frame frame =
        startResponseFrame(MessageType::modified, response.ref_msg_seq, 44);
    BinaryWriter writer{frame};
    writer.write(response.order_id);
    writer.write(response.client_order_id);
    writer.writeBytes(response.ticker);
    writer.writeI64(response.new_price_ticks);
    writer.write(response.new_total_quantity);
    writer.write(response.open_quantity);
    return frame;
}

Frame encodeTradeReport(const TradeReportResponse& response) {
    /* Encodes a 49-byte revised v1 TradeReport frame for one participating side. */
    Frame frame =
        startResponseFrame(MessageType::trade_report, response.ref_msg_seq, 37);
    BinaryWriter writer{frame};
    writer.write(response.order_id);
    writer.write(static_cast<std::uint8_t>(response.side));
    writer.writeBytes(response.ticker);
    writer.writeI64(response.price_ticks);
    writer.write(response.quantity);
    writer.write(response.sequence);
    return frame;
}

}  // namespace stock_exchange::protocol

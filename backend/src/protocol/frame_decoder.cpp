#include <stock_exchange/protocol/frame_decoder.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "protocol_codec_internal.hpp"

namespace stock_exchange::protocol {
namespace {

using detail::BinaryReader;

constexpr std::size_t frame_header_size = 2;
constexpr std::size_t message_header_size = 10;
constexpr std::size_t add_order_body_size = message_header_size + 37;
constexpr std::size_t cancel_order_body_size = message_header_size + 16;
constexpr std::size_t modify_order_body_size = message_header_size + 37;
constexpr std::size_t max_inbound_body_size = add_order_body_size;

constexpr std::size_t client_msg_seq_offset = frame_header_size + 2;
constexpr std::uint8_t protocol_version = 1;

// --- Header validation helpers ---

DecodeError makeDecodeError(
    DecodeErrorCode code,
    std::optional<std::uint64_t> client_msg_seq = std::nullopt) {
    /* Builds a DecodeError with the failure code and optional sequence token. */
    return DecodeError{
        .code = code,
        .client_msg_seq = client_msg_seq,
    };
}

bool isUnrecoverableBodyLength(std::uint16_t body_length) {
    /* Checks whether the declared body length is outside valid inbound bounds. */
    return body_length == 0 || body_length < message_header_size ||
           body_length > max_inbound_body_size;
}

std::optional<std::uint64_t> readOptionalSequence(
    std::span<const std::uint8_t> frame) {
    /* Reads client_msg_seq when the frame holds the full message header. */
    if (frame.size() < frame_header_size + message_header_size) {
        return std::nullopt;
    }
    return detail::readBigEndian<std::uint64_t>(frame, client_msg_seq_offset);
}

struct ParsedHeader {
    std::uint16_t body_length{};
    MessageType message_type{};
    std::uint64_t client_msg_seq{};
};

std::expected<ParsedHeader, DecodeError> parseAndValidateHeader(
    std::span<const std::uint8_t> frame) {
    /* Validates frame bounds, exact size, and version; returns parsed header fields. */

    // 1. Verify length prefix exists and is within recoverable bounds
    if (frame.size() < frame_header_size) {
        return std::unexpected(
            makeDecodeError(DecodeErrorCode::invalid_frame_length));
    }
    const auto body_length = detail::readBigEndian<std::uint16_t>(frame, 0);
    if (isUnrecoverableBodyLength(body_length)) {
        return std::unexpected(
            makeDecodeError(DecodeErrorCode::invalid_frame_length));
    }

    // 2. Capture client_msg_seq if readable, then validate complete frame size
    const auto client_msg_seq = readOptionalSequence(frame);
    if (frame.size() != frame_header_size + body_length) {
        return std::unexpected(makeDecodeError(
            DecodeErrorCode::invalid_payload_length, client_msg_seq));
    }

    // 3. Read message header and validate protocol version
    BinaryReader reader{frame.subspan(frame_header_size)};
    const auto message_type = static_cast<MessageType>(reader.read<std::uint8_t>());
    const auto version = reader.read<std::uint8_t>();
    const auto sequence = reader.read<std::uint64_t>();
    if (version != protocol_version) {
        return std::unexpected(makeDecodeError(
            DecodeErrorCode::unsupported_version, sequence));
    }

    return ParsedHeader{
        .body_length = body_length,
        .message_type = message_type,
        .client_msg_seq = sequence,
    };
}

// --- Field validation helpers ---

bool isTickerCharacter(std::uint8_t character) {
    /* Checks whether a byte is an uppercase ASCII letter or digit. */
    return (character >= 'A' && character <= 'Z') ||
           (character >= '0' && character <= '9');
}

bool isValidTicker(const TickerBytes& ticker) {
    /* Checks 1-4 valid ASCII chars followed only by zero padding bytes. */
    bool padding_started = false;
    bool has_character = false;
    for (const std::uint8_t character : ticker) {
        if (character == 0) {
            padding_started = true;
            continue;
        }
        if (padding_started || !isTickerCharacter(character)) {
            return false;
        }
        has_character = true;
    }
    return has_character;
}

std::expected<WireSide, DecodeError> decodeSide(
    BinaryReader& reader, std::uint64_t client_msg_seq) {
    /* Reads and validates one side byte (0 = buy, 1 = sell). */
    const auto raw_side = reader.read<std::uint8_t>();
    if (raw_side > static_cast<std::uint8_t>(WireSide::sell)) {
        return std::unexpected(
            makeDecodeError(DecodeErrorCode::invalid_side, client_msg_seq));
    }
    return static_cast<WireSide>(raw_side);
}

std::expected<TickerBytes, DecodeError> decodeTicker(
    BinaryReader& reader, std::uint64_t client_msg_seq) {
    /* Reads and validates a four-byte uppercase ASCII ticker field. */
    const TickerBytes ticker = reader.readFixedBytes<4>();
    if (!isValidTicker(ticker)) {
        return std::unexpected(
            makeDecodeError(DecodeErrorCode::invalid_ticker, client_msg_seq));
    }
    return ticker;
}

// --- Payload decoders ---

std::expected<WireAddOrderRequest, DecodeError> decodeAddOrderPayload(
    BinaryReader& reader, const ParsedHeader& header) {
    /* Validates length and decodes a revised v1 AddOrder payload. */
    if (header.body_length != add_order_body_size) {
        return std::unexpected(makeDecodeError(
            DecodeErrorCode::invalid_payload_length, header.client_msg_seq));
    }
    const auto trader_id = reader.read<std::uint64_t>();
    const auto side = decodeSide(reader, header.client_msg_seq);
    if (!side.has_value()) {
        return std::unexpected(side.error());
    }
    const auto ticker = decodeTicker(reader, header.client_msg_seq);
    if (!ticker.has_value()) {
        return std::unexpected(ticker.error());
    }
    const auto price_ticks = reader.readI64();
    const auto quantity = reader.read<std::uint64_t>();
    const auto client_order_id = reader.read<std::uint64_t>();

    return WireAddOrderRequest{
        .client_msg_seq = header.client_msg_seq,
        .trader_id = trader_id,
        .side = *side,
        .ticker = *ticker,
        .price_ticks = price_ticks,
        .quantity = quantity,
        .client_order_id = client_order_id,
    };
}

std::expected<WireCancelOrderRequest, DecodeError> decodeCancelOrderPayload(
    BinaryReader& reader, const ParsedHeader& header) {
    /* Validates length and decodes a revised v1 CancelOrder payload. */
    if (header.body_length != cancel_order_body_size) {
        return std::unexpected(makeDecodeError(
            DecodeErrorCode::invalid_payload_length, header.client_msg_seq));
    }
    const auto trader_id = reader.read<std::uint64_t>();
    const auto order_id = reader.read<std::uint64_t>();
    return WireCancelOrderRequest{
        .client_msg_seq = header.client_msg_seq,
        .trader_id = trader_id,
        .order_id = order_id,
    };
}

std::expected<WireModifyOrderRequest, DecodeError> decodeModifyOrderPayload(
    BinaryReader& reader, const ParsedHeader& header) {
    /* Validates length and decodes a revised v1 ModifyOrder payload. */
    if (header.body_length != modify_order_body_size) {
        return std::unexpected(makeDecodeError(
            DecodeErrorCode::invalid_payload_length, header.client_msg_seq));
    }
    const auto trader_id = reader.read<std::uint64_t>();
    const auto order_id = reader.read<std::uint64_t>();
    const auto ticker = decodeTicker(reader, header.client_msg_seq);
    if (!ticker.has_value()) {
        return std::unexpected(ticker.error());
    }
    const auto side = decodeSide(reader, header.client_msg_seq);
    if (!side.has_value()) {
        return std::unexpected(side.error());
    }
    const auto new_price_ticks = reader.readI64();
    const auto new_total_quantity = reader.read<std::uint64_t>();

    return WireModifyOrderRequest{
        .client_msg_seq = header.client_msg_seq,
        .trader_id = trader_id,
        .order_id = order_id,
        .ticker = *ticker,
        .side = *side,
        .new_price_ticks = new_price_ticks,
        .new_total_quantity = new_total_quantity,
    };
}

}  // namespace

// --- Decode flow ---

std::expected<WireRequest, DecodeError> decodeRequest(
    std::span<const std::uint8_t> frame) {
    /* Validates header and dispatches inbound frame decoding by MessageType. */

    // 1. Validate frame length, prefix match, and protocol version
    const auto header = parseAndValidateHeader(frame);
    if (!header.has_value()) {
        return std::unexpected(header.error());
    }

    // 2. Decode message payload starting right after the 12-byte header
    BinaryReader reader{frame.subspan(frame_header_size + message_header_size)};
    switch (header->message_type) {
        case MessageType::add_order:
            return decodeAddOrderPayload(reader, *header);
        case MessageType::cancel_order:
            return decodeCancelOrderPayload(reader, *header);
        case MessageType::modify_order:
            return decodeModifyOrderPayload(reader, *header);
        default:
            return std::unexpected(makeDecodeError(
                DecodeErrorCode::invalid_message_type, header->client_msg_seq));
    }
}

std::expected<WireAddOrderRequest, DecodeError> decodeAddOrder(
    std::span<const std::uint8_t> frame) {
    /* Validates and decodes an inbound frame as a revised v1 AddOrder request. */
    const auto request = decodeRequest(frame);
    if (!request.has_value()) {
        return std::unexpected(request.error());
    }
    if (!std::holds_alternative<WireAddOrderRequest>(*request)) {
        const auto client_msg_seq = readOptionalSequence(frame);
        return std::unexpected(
            makeDecodeError(DecodeErrorCode::invalid_message_type,
                            client_msg_seq));
    }
    return std::get<WireAddOrderRequest>(*request);
}

}  // namespace stock_exchange::protocol

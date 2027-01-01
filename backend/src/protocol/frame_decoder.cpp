#include <stock_exchange/protocol/frame_decoder.hpp>

#include <array>
#include <bit>
#include <cstddef>
#include <optional>
#include <span>

namespace stock_exchange::protocol {
namespace {

constexpr std::size_t frame_header_size = 2;
constexpr std::size_t message_header_size = 10;
constexpr std::size_t add_order_payload_size = 37;
constexpr std::size_t add_order_body_size =
    message_header_size + add_order_payload_size;

constexpr std::size_t message_type_offset = frame_header_size;
constexpr std::size_t protocol_version_offset = message_type_offset + 1;
constexpr std::size_t client_msg_seq_offset = protocol_version_offset + 1;
constexpr std::size_t trader_id_offset = frame_header_size + message_header_size;
constexpr std::size_t side_offset = trader_id_offset + sizeof(std::uint64_t);
constexpr std::size_t ticker_offset = side_offset + 1;
constexpr std::size_t price_offset = ticker_offset + 4;
constexpr std::size_t quantity_offset = price_offset + sizeof(std::int64_t);
constexpr std::size_t client_order_id_offset =
    quantity_offset + sizeof(std::uint64_t);

constexpr std::uint8_t add_order_message_type = 1;
constexpr std::uint8_t protocol_version = 1;

DecodeError makeDecodeError(
    DecodeErrorCode code,
    std::optional<std::uint64_t> client_msg_seq = std::nullopt) {
    /* Builds a DecodeError with the failure code and optional sequence token. */
    return DecodeError{
        .code = code,
        .client_msg_seq = client_msg_seq,
    };
}

std::uint16_t readBodyLength(std::span<const std::uint8_t> frame) {
    /* Reads the two-byte big-endian body length prefix from a frame. */
    return static_cast<std::uint16_t>(
        (static_cast<std::uint16_t>(frame[0]) << 8U) |
        static_cast<std::uint16_t>(frame[1]));
}

std::uint64_t readBigEndianU64(std::span<const std::uint8_t> bytes) {
    /* Converts eight big-endian bytes into a 64-bit unsigned integer. */
    std::uint64_t value = 0;
    for (std::size_t index = 0; index < sizeof(value); ++index) {
        value = (value << 8U) | bytes[index];
    }
    return value;
}

bool isTickerCharacter(std::uint8_t character) {
    /* Checks whether a byte is an uppercase ASCII letter or digit. */
    return (character >= 'A' && character <= 'Z') ||
           (character >= '0' && character <= '9');
}

std::array<std::uint8_t, 4> readTicker(std::span<const std::uint8_t> frame) {
    /* Copies the four fixed ticker bytes from an AddOrder frame payload. */
    std::array<std::uint8_t, 4> ticker{};
    for (std::size_t index = 0; index < ticker.size(); ++index) {
        ticker[index] = frame[ticker_offset + index];
    }
    return ticker;
}

bool isValidTicker(const std::array<std::uint8_t, 4>& ticker) {
    /* Checks that a ticker has 1-4 valid characters followed only by zero padding.
     * Rejects empty tickers, gaps in padding, and invalid characters. */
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

bool isUnrecoverableBodyLength(std::uint16_t body_length) {
    /* Checks whether the declared body length falls outside valid frame bounds. */
    return body_length == 0 || body_length < message_header_size ||
           body_length > add_order_body_size;
}

std::optional<std::uint64_t> readOptionalSequence(
    std::span<const std::uint8_t> frame) {
    /* Reads client_msg_seq if the frame contains the full message header. */
    if (frame.size() < frame_header_size + message_header_size) {
        return std::nullopt;
    }
    return readBigEndianU64(
        frame.subspan(client_msg_seq_offset, sizeof(std::uint64_t)));
}

std::optional<DecodeError> validateFrameHeader(
    std::span<const std::uint8_t> frame,
    std::uint16_t body_length,
    std::optional<std::uint64_t> client_msg_seq) {
    /* Checks that frame size, message type, version, and body length match v1 AddOrder.
     * Returns the first syntax error found, or empty when the header is valid. */
    if (frame.size() != frame_header_size + body_length) {
        return makeDecodeError(DecodeErrorCode::invalid_payload_length,
                               client_msg_seq);
    }
    if (frame[message_type_offset] != add_order_message_type) {
        return makeDecodeError(DecodeErrorCode::invalid_message_type,
                               client_msg_seq);
    }
    if (frame[protocol_version_offset] != protocol_version) {
        return makeDecodeError(DecodeErrorCode::unsupported_version,
                               client_msg_seq);
    }
    if (body_length != add_order_body_size) {
        return makeDecodeError(DecodeErrorCode::invalid_payload_length,
                               client_msg_seq);
    }
    return std::nullopt;
}

std::expected<WireSide, DecodeError> decodeSide(
    std::span<const std::uint8_t> frame,
    std::optional<std::uint64_t> client_msg_seq) {
    /* Reads and validates the side byte (0 = buy, 1 = sell). */
    const auto side_value = frame[side_offset];
    if (side_value > static_cast<std::uint8_t>(WireSide::sell)) {
        return std::unexpected(
            makeDecodeError(DecodeErrorCode::invalid_side, client_msg_seq));
    }
    return static_cast<WireSide>(side_value);
}

std::expected<std::array<std::uint8_t, 4>, DecodeError> decodeTicker(
    std::span<const std::uint8_t> frame,
    std::optional<std::uint64_t> client_msg_seq) {
    /* Copies and validates the four-byte uppercase ticker field. */
    const std::array<std::uint8_t, 4> ticker = readTicker(frame);
    if (!isValidTicker(ticker)) {
        return std::unexpected(
            makeDecodeError(DecodeErrorCode::invalid_ticker, client_msg_seq));
    }
    return ticker;
}

struct ValidatedAddOrderFrame {
    std::uint64_t client_msg_seq;
    WireSide side;
    std::array<std::uint8_t, 4> ticker;
};

std::expected<ValidatedAddOrderFrame, DecodeError> validateAddOrderFrame(
    std::span<const std::uint8_t> frame) {
    /* Coordinates frame length, header, side, and ticker syntax checks.
     * Returns the parsed header fields or the first syntax error found. */

    // 1. Check the two-byte length prefix exists and is in bounds
    if (frame.size() < frame_header_size) {
        return std::unexpected(
            makeDecodeError(DecodeErrorCode::invalid_frame_length));
    }
    const std::uint16_t body_length = readBodyLength(frame);
    if (isUnrecoverableBodyLength(body_length)) {
        return std::unexpected(
            makeDecodeError(DecodeErrorCode::invalid_frame_length));
    }

    // 2. Read the client sequence token if the header is long enough
    const std::optional<std::uint64_t> client_msg_seq =
        readOptionalSequence(frame);

    // 3. Validate complete frame size, type, version, and expected payload length
    if (const auto error =
            validateFrameHeader(frame, body_length, client_msg_seq)) {
        return std::unexpected(*error);
    }

    // 4. Validate side and ticker payload fields
    const auto side = decodeSide(frame, client_msg_seq);
    if (!side.has_value()) {
        return std::unexpected(side.error());
    }
    const auto ticker = decodeTicker(frame, client_msg_seq);
    if (!ticker.has_value()) {
        return std::unexpected(ticker.error());
    }

    return ValidatedAddOrderFrame{
        .client_msg_seq = *client_msg_seq,
        .side = *side,
        .ticker = *ticker,
    };
}

}  // namespace

std::expected<WireAddOrderRequest, DecodeError> decodeAddOrder(
    std::span<const std::uint8_t> frame) {
    /* Validates and decodes a complete version 1 AddOrder frame.
     * Returns the typed request fields or a syntax error without mutating state. */

    // 1. Validate frame header, side, and ticker bytes
    auto validated_frame = validateAddOrderFrame(frame);
    if (!validated_frame.has_value()) {
        return std::unexpected(validated_frame.error());
    }

    // 2. Decode numeric payload fields from big-endian bytes
    const auto trader_id = readBigEndianU64(
        frame.subspan(trader_id_offset, sizeof(std::uint64_t)));
    const auto price_bits = readBigEndianU64(
        frame.subspan(price_offset, sizeof(std::int64_t)));
    const auto quantity = readBigEndianU64(
        frame.subspan(quantity_offset, sizeof(std::uint64_t)));
    const auto client_order_id = readBigEndianU64(
        frame.subspan(client_order_id_offset, sizeof(std::uint64_t)));

    // 3. Assemble and return the decoded request
    return WireAddOrderRequest{
        .client_msg_seq = validated_frame->client_msg_seq,
        .trader_id = trader_id,
        .side = validated_frame->side,
        .ticker = validated_frame->ticker,
        .price_ticks = std::bit_cast<std::int64_t>(price_bits),
        .quantity = quantity,
        .client_order_id = client_order_id,
    };
}

}  // namespace stock_exchange::protocol

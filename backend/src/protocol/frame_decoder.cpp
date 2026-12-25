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
constexpr std::size_t add_order_payload_size = 29;
constexpr std::size_t add_order_body_size =
    message_header_size + add_order_payload_size;

constexpr std::size_t message_type_offset = frame_header_size;
constexpr std::size_t protocol_version_offset = message_type_offset + 1;
constexpr std::size_t client_msg_seq_offset = protocol_version_offset + 1;
constexpr std::size_t side_offset = frame_header_size + message_header_size;
constexpr std::size_t ticker_offset = side_offset + 1;
constexpr std::size_t price_offset = ticker_offset + 4;
constexpr std::size_t quantity_offset = price_offset + sizeof(std::int64_t);
constexpr std::size_t client_order_id_offset =
    quantity_offset + sizeof(std::uint64_t);

constexpr std::uint8_t add_order_message_type = 1;
constexpr std::uint8_t protocol_version = 1;

DecodeError make_decode_error(
    DecodeErrorCode code,
    std::optional<std::uint64_t> client_msg_seq = std::nullopt) {
    return DecodeError{
        .code = code,
        .client_msg_seq = client_msg_seq,
    };
}

std::uint64_t read_big_endian_u64(
    std::span<const std::uint8_t> bytes) {
    std::uint64_t value = 0;
    for (std::size_t index = 0; index < sizeof(value); ++index) {
        value = (value << 8U) | bytes[index];
    }
    return value;
}

bool is_ticker_character(std::uint8_t character) {
    return (character >= 'A' && character <= 'Z') ||
           (character >= '0' && character <= '9');
}

bool is_valid_ticker(const std::array<std::uint8_t, 4>& ticker) {
    bool padding_started = false;
    bool has_character = false;

    for (const std::uint8_t character : ticker) {
        if (character == 0) {
            padding_started = true;
            continue;
        }
        if (padding_started || !is_ticker_character(character)) {
            return false;
        }
        has_character = true;
    }

    return has_character;
}

struct ValidatedAddOrderFrame {
    std::uint64_t client_msg_seq;
    WireSide side;
    std::array<std::uint8_t, 4> ticker;
};

std::expected<ValidatedAddOrderFrame, DecodeError> validate_add_order_frame(
    std::span<const std::uint8_t> frame) {
    if (frame.size() < frame_header_size) {
        return std::unexpected(
            make_decode_error(DecodeErrorCode::invalid_frame_length));
    }

    const std::uint16_t body_length = static_cast<std::uint16_t>(
        (static_cast<std::uint16_t>(frame[0]) << 8U) |
        static_cast<std::uint16_t>(frame[1]));
    if (body_length == 0 || body_length < message_header_size ||
        body_length > add_order_body_size) {
        return std::unexpected(
            make_decode_error(DecodeErrorCode::invalid_frame_length));
    }

    std::optional<std::uint64_t> client_msg_seq;
    if (frame.size() >= frame_header_size + message_header_size) {
        client_msg_seq = read_big_endian_u64(
            frame.subspan(client_msg_seq_offset, sizeof(std::uint64_t)));
    }

    if (frame.size() != frame_header_size + body_length) {
        return std::unexpected(make_decode_error(
            DecodeErrorCode::invalid_payload_length, client_msg_seq));
    }
    if (frame[message_type_offset] != add_order_message_type) {
        return std::unexpected(make_decode_error(
            DecodeErrorCode::invalid_message_type, client_msg_seq));
    }
    if (frame[protocol_version_offset] != protocol_version) {
        return std::unexpected(make_decode_error(
            DecodeErrorCode::unsupported_version, client_msg_seq));
    }
    if (body_length != add_order_body_size) {
        return std::unexpected(make_decode_error(
            DecodeErrorCode::invalid_payload_length, client_msg_seq));
    }

    const auto side_value = frame[side_offset];
    if (side_value > static_cast<std::uint8_t>(WireSide::sell)) {
        return std::unexpected(make_decode_error(
            DecodeErrorCode::invalid_side, client_msg_seq));
    }

    std::array<std::uint8_t, 4> ticker{};
    for (std::size_t index = 0; index < ticker.size(); ++index) {
        ticker[index] = frame[ticker_offset + index];
    }
    if (!is_valid_ticker(ticker)) {
        return std::unexpected(make_decode_error(
            DecodeErrorCode::invalid_ticker, client_msg_seq));
    }

    return ValidatedAddOrderFrame{
        .client_msg_seq = *client_msg_seq,
        .side = static_cast<WireSide>(side_value),
        .ticker = ticker,
    };
}

}  // namespace

std::expected<WireAddOrderRequest, DecodeError> decodeAddOrder(
    std::span<const std::uint8_t> frame) {
    auto validated_frame = validate_add_order_frame(frame);
    if (!validated_frame.has_value()) {
        return std::unexpected(validated_frame.error());
    }

    const auto price_bits = read_big_endian_u64(
        frame.subspan(price_offset, sizeof(std::int64_t)));
    const auto quantity = read_big_endian_u64(
        frame.subspan(quantity_offset, sizeof(std::uint64_t)));
    const auto client_order_id = read_big_endian_u64(
        frame.subspan(client_order_id_offset, sizeof(std::uint64_t)));

    return WireAddOrderRequest{
        .client_msg_seq = validated_frame->client_msg_seq,
        .side = validated_frame->side,
        .ticker = validated_frame->ticker,
        .price_ticks = std::bit_cast<std::int64_t>(price_bits),
        .quantity = quantity,
        .client_order_id = client_order_id,
    };
}

}  // namespace stock_exchange::protocol

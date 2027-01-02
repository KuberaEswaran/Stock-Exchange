#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <span>

#include <stock_exchange/protocol/messages.hpp>

namespace stock_exchange::protocol {

enum class DecodeErrorCode {
    invalid_frame_length,
    invalid_payload_length,
    invalid_message_type,
    unsupported_version,
    invalid_side,
    invalid_ticker,
};

struct DecodeError {
    DecodeErrorCode code{};
    // Set only when the message header was readable.
    std::optional<std::uint64_t> client_msg_seq;
};

// --- Decode flow (syntax checks only; business rules belong in MatchingEngine) ---

std::expected<WireRequest, DecodeError> decodeRequest(
    std::span<const std::uint8_t> frame);

std::expected<WireAddOrderRequest, DecodeError> decodeAddOrder(
    std::span<const std::uint8_t> frame);

}  // namespace stock_exchange::protocol

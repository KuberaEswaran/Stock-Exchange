#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace stock_exchange::protocol {

// Complete big-endian wire frame bytes.
using Frame = std::vector<std::uint8_t>;

enum class WireSide : std::uint8_t {
    buy = 0,
    sell = 1,
};

// Version 1 omits TraderId.
struct WireAddOrderRequest {
    std::uint64_t client_msg_seq{};
    WireSide side{};
    std::array<std::uint8_t, 4> ticker{};
    std::int64_t price_ticks{};
    std::uint64_t quantity{};
    std::uint64_t client_order_id{};
};

enum class RejectionReason : std::uint8_t {
    malformed_request = 1,
    unknown_symbol = 2,
    invalid_price = 3,
    invalid_quantity = 4,
    duplicate_order = 5,
};

struct AcceptedResponse {
    std::uint64_t ref_msg_seq{};
};

struct RejectedResponse {
    std::uint64_t ref_msg_seq{};
    RejectionReason reason{};
};

}  // namespace stock_exchange::protocol

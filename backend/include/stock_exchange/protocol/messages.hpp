#pragma once

#include <array>
#include <cstdint>
#include <variant>
#include <vector>

namespace stock_exchange::protocol {

// Complete big-endian wire frame bytes.
using Frame = std::vector<std::uint8_t>;
using TickerBytes = std::array<std::uint8_t, 4>;

enum class MessageType : std::uint8_t {
    add_order = 1,
    accepted = 2,
    rejected = 3,
    cancel_order = 4,
    modify_order = 5,
    cancelled = 6,
    modified = 7,
    trade_report = 8,
};

enum class WireSide : std::uint8_t {
    buy = 0,
    sell = 1,
};

// --- Request messages ---

struct WireAddOrderRequest {
    std::uint64_t client_msg_seq{};
    std::uint64_t trader_id{};
    WireSide side{};
    TickerBytes ticker{};
    std::int64_t price_ticks{};
    std::uint64_t quantity{};
    std::uint64_t client_order_id{};
};

struct WireCancelOrderRequest {
    std::uint64_t client_msg_seq{};
    std::uint64_t trader_id{};
    std::uint64_t order_id{};
};

struct WireModifyOrderRequest {
    std::uint64_t client_msg_seq{};
    std::uint64_t trader_id{};
    std::uint64_t order_id{};
    TickerBytes ticker{};
    WireSide side{};
    std::int64_t new_price_ticks{};
    std::uint64_t new_total_quantity{};
};

using WireRequest = std::variant<WireAddOrderRequest,
                                 WireCancelOrderRequest,
                                 WireModifyOrderRequest>;

// --- Response messages ---

enum class RejectionReason : std::uint8_t {
    malformed_request = 1,
    unknown_symbol = 2,
    invalid_price = 3,
    invalid_quantity = 4,
    duplicate_order = 5,
    unsupported_order_type = 6,
    order_not_found = 7,
    wrong_owner = 8,
    order_not_open = 9,
    cannot_change_symbol = 10,
    cannot_change_side = 11,
    order_id_exhausted = 12,
    order_id_collision = 13,
    journal_write_failed = 14,
};

struct AcceptedResponse {
    std::uint64_t ref_msg_seq{};
    std::uint64_t order_id{};
};

struct RejectedResponse {
    std::uint64_t ref_msg_seq{};
    RejectionReason reason{};
};

struct CancelledResponse {
    std::uint64_t ref_msg_seq{};
    std::uint64_t order_id{};
    std::uint64_t client_order_id{};
    TickerBytes ticker{};
    std::uint64_t cancelled_quantity{};
};

struct ModifiedResponse {
    std::uint64_t ref_msg_seq{};
    std::uint64_t order_id{};
    std::uint64_t client_order_id{};
    TickerBytes ticker{};
    std::int64_t new_price_ticks{};
    std::uint64_t new_total_quantity{};
    std::uint64_t open_quantity{};
};

// Sent separately to buyer and seller with only their own order_id and side.
struct TradeReportResponse {
    std::uint64_t ref_msg_seq{};
    std::uint64_t order_id{};
    WireSide side{};
    TickerBytes ticker{};
    std::int64_t price_ticks{};
    std::uint64_t quantity{};
    std::uint64_t sequence{};
};

}  // namespace stock_exchange::protocol

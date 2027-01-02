#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include <stock_exchange/matching_core/matching_engine.hpp>

namespace stock_exchange::journal {

// Pure byte codec for journal records (no file I/O).
//
// Encode flow: encodeJournalRecord() -> calls computeCrc32()
// Decode flow: decodeJournalRecord() -> checks length + computeCrc32() -> command

enum class JournalCommandType : std::uint8_t {
    add_order = 1,
    cancel_order = 2,
    modify_order = 3,
};

using JournalCommand = std::variant<matching_core::AddOrderCommand,
                                    matching_core::CancelOrderCommand,
                                    matching_core::ModifyOrderCommand>;

// Persisted with TraderId only; SessionId is never recovery or ownership identity.
struct JournalRecord {
    matching_core::SeqNo sequence{};
    matching_core::Timestamp timestamp{};
    JournalCommand command{};
};

struct JournalError {
    std::string operation;
    int error_number{};
    std::string message;
};

struct ReplayResult {
    std::vector<matching_core::SymbolId> symbols;
    std::vector<JournalRecord> records;
    // Byte offset immediately after the last valid record (for tail truncation).
    std::uint64_t valid_end_offset{};
    bool truncated_tail{};
};

constexpr std::size_t journal_length_prefix_size = 2;
constexpr std::size_t journal_body_header_size = 17;
constexpr std::size_t journal_crc_size = 4;

constexpr std::size_t journal_add_order_body_size =
    journal_body_header_size + 38;
constexpr std::size_t journal_cancel_order_body_size =
    journal_body_header_size + 16;
constexpr std::size_t journal_modify_order_body_size =
    journal_body_header_size + 37;

// --- Encode flow (command -> bytes) ---

// Encodes [u16 body_length][u64 seq][u64 ts][u8 type][payload][u32 crc32].
std::vector<std::uint8_t> encodeJournalRecord(const JournalRecord& record);

// --- Decode flow (bytes -> command) ---

std::expected<JournalRecord, JournalError> decodeJournalRecord(
    std::span<const std::uint8_t> record_bytes);

// --- Checksum (used by both encode and decode) ---

// IEEE 802.3 CRC-32 checksum over raw record bytes.
std::uint32_t computeCrc32(std::span<const std::uint8_t> bytes);

}  // namespace stock_exchange::journal

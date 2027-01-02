#include <stock_exchange/journal/journal_record.hpp>

#include <cstddef>
#include <cstdint>

#include "journal_codec_internal.hpp"

namespace stock_exchange::journal {
namespace {

using detail::BinaryReader;
using detail::BinaryWriter;
using detail::Overloaded;

constexpr std::uint32_t crc32_polynomial = 0xEDB88320U;

JournalError makeCorruptError(const char* message) {
    /* Builds a JournalError for invalid or corrupted journal record bytes. */
    return JournalError{
        .operation = "decode_record",
        .error_number = 0,
        .message = message,
    };
}

std::expected<matching_core::Side, JournalError> decodeSide(
    std::uint8_t raw_side) {
    /* Validates and converts a persisted side byte into matching_core::Side. */
    if (raw_side == static_cast<std::uint8_t>(matching_core::Side::buy)) {
        return matching_core::Side::buy;
    }
    if (raw_side == static_cast<std::uint8_t>(matching_core::Side::sell)) {
        return matching_core::Side::sell;
    }
    return std::unexpected(makeCorruptError("invalid side byte in journal"));
}

std::expected<matching_core::OrderType, JournalError> decodeOrderType(
    std::uint8_t raw_type) {
    /* Validates and converts a persisted order-type byte into OrderType. */
    if (raw_type == static_cast<std::uint8_t>(matching_core::OrderType::limit)) {
        return matching_core::OrderType::limit;
    }
    if (raw_type ==
        static_cast<std::uint8_t>(matching_core::OrderType::market)) {
        return matching_core::OrderType::market;
    }
    return std::unexpected(
        makeCorruptError("invalid order type byte in journal"));
}

std::expected<JournalCommand, JournalError> decodeAddOrder(BinaryReader& reader) {
    /* Reads one AddOrder command payload sequentially from reader. */
    const auto trader_id = reader.read<matching_core::TraderId>();
    const auto client_order_id = reader.read<matching_core::ClientOrderId>();
    const auto symbol = reader.read<matching_core::SymbolId>();
    const auto side = decodeSide(reader.read<std::uint8_t>());
    if (!side.has_value()) {
        return std::unexpected(side.error());
    }
    const auto type = decodeOrderType(reader.read<std::uint8_t>());
    if (!type.has_value()) {
        return std::unexpected(type.error());
    }
    const auto price = reader.readI64();
    const auto quantity = reader.read<matching_core::Quantity>();
    return matching_core::AddOrderCommand{
        .trader_id = trader_id,
        .client_order_id = client_order_id,
        .symbol = symbol,
        .side = *side,
        .type = *type,
        .price = price,
        .quantity = quantity,
    };
}

JournalCommand decodeCancelOrder(BinaryReader& reader) {
    /* Reads one CancelOrder command payload sequentially from reader. */
    const auto trader_id = reader.read<matching_core::TraderId>();
    const auto order_id = reader.read<matching_core::OrderId>();
    return matching_core::CancelOrderCommand{
        .trader_id = trader_id,
        .order_id = order_id,
    };
}

std::expected<JournalCommand, JournalError> decodeModifyOrder(
    BinaryReader& reader) {
    /* Reads one ModifyOrder command payload sequentially from reader. */
    const auto trader_id = reader.read<matching_core::TraderId>();
    const auto order_id = reader.read<matching_core::OrderId>();
    const auto symbol = reader.read<matching_core::SymbolId>();
    const auto side = decodeSide(reader.read<std::uint8_t>());
    if (!side.has_value()) {
        return std::unexpected(side.error());
    }
    const auto new_price = reader.readI64();
    const auto new_total_quantity = reader.read<matching_core::Quantity>();
    return matching_core::ModifyOrderCommand{
        .trader_id = trader_id,
        .order_id = order_id,
        .symbol = symbol,
        .side = *side,
        .new_price = new_price,
        .new_total_quantity = new_total_quantity,
    };
}

std::expected<std::size_t, JournalError> validateRecordFrame(
    std::span<const std::uint8_t> record_bytes) {
    /* Checks minimum size, declared length, and CRC-32; returns body length. */
    constexpr std::size_t minimum_record_size =
        journal_length_prefix_size + journal_body_header_size + journal_crc_size;
    if (record_bytes.size() < minimum_record_size) {
        return std::unexpected(makeCorruptError("journal record is truncated"));
    }
    const auto body_length = static_cast<std::size_t>(
        detail::readBigEndian<std::uint16_t>(record_bytes, 0));
    const std::size_t expected_size =
        journal_length_prefix_size + body_length + journal_crc_size;
    if (record_bytes.size() != expected_size) {
        return std::unexpected(
            makeCorruptError("journal record length mismatch"));
    }
    const std::size_t crc_offset = expected_size - journal_crc_size;
    const auto stored_crc =
        detail::readBigEndian<std::uint32_t>(record_bytes, crc_offset);
    if (stored_crc != computeCrc32(record_bytes.first(crc_offset))) {
        return std::unexpected(
            makeCorruptError("journal record CRC-32 mismatch"));
    }
    return body_length;
}

std::expected<JournalCommand, JournalError> decodeCommand(
    JournalCommandType command_type,
    BinaryReader& reader,
    std::size_t body_length) {
    /* Checks per-type body length and decodes the matching command payload. */
    switch (command_type) {
        case JournalCommandType::add_order:
            if (body_length != journal_add_order_body_size) {
                return std::unexpected(
                    makeCorruptError("invalid AddOrder body length"));
            }
            return decodeAddOrder(reader);
        case JournalCommandType::cancel_order:
            if (body_length != journal_cancel_order_body_size) {
                return std::unexpected(
                    makeCorruptError("invalid CancelOrder body length"));
            }
            return decodeCancelOrder(reader);
        case JournalCommandType::modify_order:
            if (body_length != journal_modify_order_body_size) {
                return std::unexpected(
                    makeCorruptError("invalid ModifyOrder body length"));
            }
            return decodeModifyOrder(reader);
        default:
            return std::unexpected(
                makeCorruptError("unknown command type in journal"));
    }
}

void encodeCommand(BinaryWriter& writer, const JournalCommand& command) {
    /* Writes the command type byte and fixed payload for one JournalCommand. */
    std::visit(
        Overloaded{
            [&writer](const matching_core::AddOrderCommand& add) {
                writer.write(
                    static_cast<std::uint8_t>(JournalCommandType::add_order));
                writer.write(add.trader_id);
                writer.write(add.client_order_id);
                writer.write(add.symbol);
                writer.write(static_cast<std::uint8_t>(add.side));
                writer.write(static_cast<std::uint8_t>(add.type));
                writer.writeI64(add.price);
                writer.write(add.quantity);
            },
            [&writer](const matching_core::CancelOrderCommand& cancel) {
                writer.write(static_cast<std::uint8_t>(
                    JournalCommandType::cancel_order));
                writer.write(cancel.trader_id);
                writer.write(cancel.order_id);
            },
            [&writer](const matching_core::ModifyOrderCommand& modify) {
                writer.write(static_cast<std::uint8_t>(
                    JournalCommandType::modify_order));
                writer.write(modify.trader_id);
                writer.write(modify.order_id);
                writer.write(modify.symbol);
                writer.write(static_cast<std::uint8_t>(modify.side));
                writer.writeI64(modify.new_price);
                writer.write(modify.new_total_quantity);
            },
        },
        command);
}

}  // namespace

// --- Encode flow (command -> bytes) ---

std::vector<std::uint8_t> encodeJournalRecord(const JournalRecord& record) {
    /* Encodes one JournalRecord with its length prefix and trailing CRC-32. */

    // 1. Reserve length prefix and write sequence and timestamp
    std::vector<std::uint8_t> out;
    out.reserve(journal_length_prefix_size + journal_add_order_body_size +
                journal_crc_size);
    BinaryWriter writer{out};
    writer.write<std::uint16_t>(0);
    writer.write(record.sequence);
    writer.write(record.timestamp);

    // 2. Write command type byte and payload
    encodeCommand(writer, record.command);

    // 3. Backfill body_length and append CRC-32 over [length + body]
    const auto body_length =
        static_cast<std::uint16_t>(out.size() - journal_length_prefix_size);
    writer.writeAt(0, body_length);
    writer.write(computeCrc32(out));
    return out;
}

// --- Decode flow (bytes -> command) ---

std::expected<JournalRecord, JournalError> decodeJournalRecord(
    std::span<const std::uint8_t> record_bytes) {
    /* Validates a journal record frame and decodes its header and command. */

    // 1. Validate minimum size, declared length, and CRC-32
    const auto body_length = validateRecordFrame(record_bytes);
    if (!body_length.has_value()) {
        return std::unexpected(body_length.error());
    }

    // 2. Read length prefix and header fields sequentially
    BinaryReader reader{record_bytes};
    reader.read<std::uint16_t>();
    const auto sequence = reader.read<matching_core::SeqNo>();
    const auto timestamp = reader.read<matching_core::Timestamp>();
    const auto command_type =
        static_cast<JournalCommandType>(reader.read<std::uint8_t>());

    // 3. Decode command payload for the validated command type
    const auto command = decodeCommand(command_type, reader, *body_length);
    if (!command.has_value()) {
        return std::unexpected(command.error());
    }
    return JournalRecord{
        .sequence = sequence,
        .timestamp = timestamp,
        .command = *command,
    };
}

// --- Checksum (used by both encode and decode) ---

std::uint32_t computeCrc32(std::span<const std::uint8_t> bytes) {
    /* Computes the standard IEEE 802.3 CRC-32 checksum over bytes. */
    std::uint32_t crc = 0xFFFFFFFFU;
    for (const std::uint8_t byte : bytes) {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit) {
            const bool lowest_bit_set = (crc & 1U) != 0U;
            crc >>= 1U;
            if (lowest_bit_set) {
                crc ^= crc32_polynomial;
            }
        }
    }
    return ~crc;
}

}  // namespace stock_exchange::journal

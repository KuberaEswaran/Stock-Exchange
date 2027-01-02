#include <stock_exchange/journal/command_journal.hpp>

#include <array>
#include <bit>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <utility>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "journal_codec_internal.hpp"

namespace stock_exchange::journal {
namespace {

using detail::BinaryReader;
using detail::BinaryWriter;
using detail::Overloaded;

constexpr int invalid_fd = -1;
constexpr std::array<std::uint8_t, 4> journal_magic{'S', 'E', 'J', 'L'};
constexpr std::uint32_t journal_format_version = 1;
constexpr std::size_t journal_header_prefix_size = 12;

// --- Shared helpers ---

JournalError makeSystemError(const char* operation, int error_number) {
    /* Builds a JournalError from an OS operation name and errno value. */
    return JournalError{
        .operation = operation,
        .error_number = error_number,
        .message = std::strerror(error_number),
    };
}

JournalError makeFormatError(const char* operation, const char* message) {
    /* Builds a JournalError for invalid journal headers or mid-file corruption. */
    return JournalError{
        .operation = operation,
        .error_number = 0,
        .message = message,
    };
}

// --- Write flow helpers ---

std::vector<std::uint8_t> encodeHeader(
    const std::vector<matching_core::SymbolId>& symbols) {
    /* Encodes the journal file header: magic, version, count, and symbol IDs. */
    std::vector<std::uint8_t> header;
    header.reserve(journal_header_prefix_size + (symbols.size() * 4));
    BinaryWriter writer{header};
    writer.writeBytes(journal_magic);
    writer.write(journal_format_version);
    writer.write(static_cast<std::uint32_t>(symbols.size()));
    for (const matching_core::SymbolId symbol : symbols) {
        writer.write(symbol);
    }
    return header;
}

std::expected<void, JournalError> writeAll(
    int fd, std::span<const std::uint8_t> bytes) {
    /* Writes every byte in bytes to fd, retrying EINTR and partial writes. */
    std::size_t written_total = 0;
    while (written_total < bytes.size()) {
        const ssize_t written =
            ::write(fd, bytes.data() + written_total,
                    bytes.size() - written_total);
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            return std::unexpected(makeSystemError("write", errno));
        }
        if (written == 0) {
            return std::unexpected(
                makeFormatError("write", "write returned zero bytes"));
        }
        written_total += static_cast<std::size_t>(written);
    }
    return {};
}

std::expected<void, JournalError> readExactBytes(
    int fd, std::span<std::uint8_t> destination) {
    /* Reads exactly destination.size() bytes from fd, retrying EINTR and partial reads. */
    std::size_t read_total = 0;
    while (read_total < destination.size()) {
        const ssize_t bytes_read = ::read(
            fd, destination.data() + read_total,
            destination.size() - read_total);
        if (bytes_read < 0) {
            if (errno == EINTR) {
                continue;
            }
            return std::unexpected(makeSystemError("read", errno));
        }
        if (bytes_read == 0) {
            return std::unexpected(
                makeFormatError("read_header", "journal header is truncated"));
        }
        read_total += static_cast<std::size_t>(bytes_read);
    }
    return {};
}

std::expected<std::uint32_t, JournalError> parseHeaderPrefix(
    std::span<const std::uint8_t> prefix) {
    /* Validates magic bytes and format version; returns the declared symbol count. */
    if (prefix.size() < journal_header_prefix_size) {
        return std::unexpected(
            makeFormatError("read_header", "journal header is truncated"));
    }
    for (std::size_t index = 0; index < journal_magic.size(); ++index) {
        if (prefix[index] != journal_magic[index]) {
            return std::unexpected(
                makeFormatError("read_header", "invalid journal magic bytes"));
        }
    }
    BinaryReader reader{prefix.subspan(journal_magic.size())};
    const auto version = reader.read<std::uint32_t>();
    if (version != journal_format_version) {
        return std::unexpected(
            makeFormatError("read_header", "unsupported journal format version"));
    }
    return reader.read<std::uint32_t>();
}

std::vector<matching_core::SymbolId> readSymbolTable(
    std::span<const std::uint8_t> symbol_bytes, std::uint32_t symbol_count) {
    /* Reads symbol_count big-endian SymbolId entries from symbol_bytes. */
    BinaryReader reader{symbol_bytes};
    std::vector<matching_core::SymbolId> symbols;
    symbols.reserve(symbol_count);
    for (std::uint32_t index = 0; index < symbol_count; ++index) {
        symbols.push_back(reader.read<matching_core::SymbolId>());
    }
    return symbols;
}

std::expected<void, JournalError> verifyExistingHeaderAndSeekEnd(
    int fd, const std::vector<matching_core::SymbolId>& symbols) {
    /* Reads only the file header, verifies symbols match, and seeks to EOF. */

    // 1. Read and validate the 12-byte header prefix
    std::array<std::uint8_t, journal_header_prefix_size> prefix{};
    if (const auto result = readExactBytes(fd, prefix); !result.has_value()) {
        return std::unexpected(result.error());
    }
    const auto symbol_count = parseHeaderPrefix(prefix);
    if (!symbol_count.has_value()) {
        return std::unexpected(symbol_count.error());
    }

    // 2. Read and compare the symbol table against expected symbols
    const std::size_t symbol_bytes_size =
        static_cast<std::size_t>(*symbol_count) *
        sizeof(matching_core::SymbolId);
    std::vector<std::uint8_t> symbol_bytes(symbol_bytes_size);
    if (const auto result = readExactBytes(fd, symbol_bytes);
        !result.has_value()) {
        return std::unexpected(
            makeFormatError("read_header", "journal symbol table is truncated"));
    }
    if (readSymbolTable(symbol_bytes, *symbol_count) != symbols) {
        return std::unexpected(makeFormatError(
            "open", "journal symbol table does not match configured symbols"));
    }

    // 3. Position the descriptor at EOF so subsequent writes append
    if (::lseek(fd, 0, SEEK_END) < 0) {
        return std::unexpected(makeSystemError("lseek", errno));
    }
    return {};
}

// --- Replay flow helpers ---

struct ParsedHeader {
    std::vector<matching_core::SymbolId> symbols;
    std::size_t records_offset{};
};

std::expected<std::vector<std::uint8_t>, JournalError> readEntireFile(int fd) {
    /* Reads the complete contents of an open file descriptor into memory. */
    struct stat file_stat{};
    if (::fstat(fd, &file_stat) != 0) {
        return std::unexpected(makeSystemError("fstat", errno));
    }

    if (file_stat.st_size < 0) {
        return std::unexpected(
            makeFormatError("fstat", "journal file size is negative"));
    }
    const auto file_size = static_cast<std::size_t>(file_stat.st_size);
    std::vector<std::uint8_t> data(file_size);
    std::size_t read_total = 0;
    while (read_total < file_size) {
        const ssize_t bytes_read =
            ::read(fd, data.data() + read_total, file_size - read_total);
        if (bytes_read < 0) {
            if (errno == EINTR) {
                continue;
            }
            return std::unexpected(makeSystemError("read", errno));
        }
        if (bytes_read == 0) {
            break;
        }
        read_total += static_cast<std::size_t>(bytes_read);
    }
    data.resize(read_total);
    return data;
}

std::expected<ParsedHeader, JournalError> parseHeader(
    std::span<const std::uint8_t> data) {
    /* Validates magic bytes, format version, and symbol table in file header. */
    const auto symbol_count = parseHeaderPrefix(data);
    if (!symbol_count.has_value()) {
        return std::unexpected(symbol_count.error());
    }
    const std::size_t symbol_bytes_size =
        static_cast<std::size_t>(*symbol_count) *
        sizeof(matching_core::SymbolId);
    const std::size_t header_size =
        journal_header_prefix_size + symbol_bytes_size;
    if (data.size() < header_size) {
        return std::unexpected(makeFormatError(
            "read_header", "journal symbol table is truncated"));
    }

    return ParsedHeader{
        .symbols = readSymbolTable(
            data.subspan(journal_header_prefix_size, symbol_bytes_size),
            *symbol_count),
        .records_offset = header_size,
    };
}

std::expected<ReplayResult, JournalError> parseRecords(
    std::span<const std::uint8_t> all_bytes, const ParsedHeader& header) {
    /* Parses records after header; flags a bad tail and errors on mid-file corruption. */
    ReplayResult result{
        .symbols = header.symbols,
        .records = {},
        .valid_end_offset = header.records_offset,
        .truncated_tail = false,
    };

    std::size_t offset = header.records_offset;
    while (offset < all_bytes.size()) {
        const std::size_t remaining = all_bytes.size() - offset;
        if (remaining < journal_length_prefix_size) {
            result.truncated_tail = true;
            break;
        }
        const auto body_length = static_cast<std::size_t>(
            detail::readBigEndian<std::uint16_t>(all_bytes, offset));
        const std::size_t record_size =
            journal_length_prefix_size + body_length + journal_crc_size;
        if (record_size > remaining) {
            result.truncated_tail = true;
            break;
        }

        const auto decoded =
            decodeJournalRecord(all_bytes.subspan(offset, record_size));
        if (!decoded.has_value()) {
            if (offset + record_size == all_bytes.size()) {
                result.truncated_tail = true;
                break;
            }
            return std::unexpected(decoded.error());
        }

        result.records.push_back(*decoded);
        offset += record_size;
        result.valid_end_offset = offset;
    }

    return result;
}

void hashU64(std::uint64_t& hash, std::uint64_t value) {
    /* Folds one 64-bit integer into an FNV-1a hash byte by byte. */
    constexpr std::uint64_t fnv_prime = 1099511628211ULL;
    for (std::size_t shift = 0; shift < 64; shift += 8) {
        hash ^= (value >> shift) & 0xFFULL;
        hash *= fnv_prime;
    }
}

}  // namespace

// --- Lifetime (RAII file descriptor) ---

CommandJournal::CommandJournal(int file_descriptor)
    : file_descriptor_(file_descriptor) {
    /* Takes ownership of an already-opened POSIX journal file descriptor. */
}

CommandJournal::~CommandJournal() {
    /* Closes the underlying file descriptor if still open. */
    close();
}

CommandJournal::CommandJournal(CommandJournal&& other) noexcept
    : file_descriptor_(std::exchange(other.file_descriptor_, invalid_fd)) {
    /* Transfers file descriptor ownership from other. */
}

CommandJournal& CommandJournal::operator=(CommandJournal&& other) noexcept {
    /* Closes any current file descriptor and transfers ownership from other. */
    if (this != &other) {
        close();
        file_descriptor_ = std::exchange(other.file_descriptor_, invalid_fd);
    }
    return *this;
}

// --- Write flow (live orders): open() -> append() -> [sync()] -> close() ---

std::expected<CommandJournal, JournalError> CommandJournal::open(
    const std::filesystem::path& path,
    const std::vector<matching_core::SymbolId>& symbols) {
    /* Opens a journal file for append, writing a new header or verifying the existing one. */

    // 1. Open or create the journal file for reading and writing
    const int fd = ::open(path.c_str(), O_RDWR | O_CREAT, 0644);
    if (fd == invalid_fd) {
        return std::unexpected(makeSystemError("open", errno));
    }

    struct stat file_stat{};
    if (::fstat(fd, &file_stat) != 0) {
        const int error_number = errno;
        ::close(fd);
        return std::unexpected(makeSystemError("fstat", error_number));
    }

    // 2. Write a new header for empty files or verify an existing header
    const auto init_result =
        file_stat.st_size == 0
            ? writeAll(fd, encodeHeader(symbols))
            : verifyExistingHeaderAndSeekEnd(fd, symbols);
    if (!init_result.has_value()) {
        ::close(fd);
        return std::unexpected(init_result.error());
    }

    return CommandJournal{fd};
}

std::expected<void, JournalError> CommandJournal::append(
    const JournalRecord& record) {
    /* Encodes record and hands all bytes to the OS via write() without fsync(). */
    if (file_descriptor_ == invalid_fd) {
        return std::unexpected(makeSystemError("write", EBADF));
    }
    const std::vector<std::uint8_t> encoded = encodeJournalRecord(record);
    return writeAll(file_descriptor_, encoded);
}

std::expected<void, JournalError> CommandJournal::sync() {
    /* Flushes journal data to storage via fsync() for separate durability measurement. */
    if (file_descriptor_ == invalid_fd) {
        return std::unexpected(makeSystemError("fsync", EBADF));
    }
    if (::fsync(file_descriptor_) != 0) {
        return std::unexpected(makeSystemError("fsync", errno));
    }
    return {};
}

void CommandJournal::close() noexcept {
    /* Closes the journal file descriptor if open; safe to call multiple times. */
    if (file_descriptor_ != invalid_fd) {
        ::close(file_descriptor_);
        file_descriptor_ = invalid_fd;
    }
}

// --- Replay flow (restart / recovery): readAll() -> [truncateToOffset()] -> replayIntoEngine() -> [hashTrades()] ---

std::expected<ReplayResult, JournalError> CommandJournal::readAll(
    const std::filesystem::path& path) {
    /* Reads and validates the journal header and all records sequentially.
     * Reports an incomplete/corrupt tail for truncation; errors on mid-file corruption. */

    // 1. Open read-only and load the journal bytes
    const int fd = ::open(path.c_str(), O_RDONLY);
    if (fd == invalid_fd) {
        return std::unexpected(makeSystemError("open", errno));
    }
    const auto data = readEntireFile(fd);
    ::close(fd);
    if (!data.has_value()) {
        return std::unexpected(data.error());
    }

    // 2. Validate file header and symbol table
    const auto header = parseHeader(*data);
    if (!header.has_value()) {
        return std::unexpected(header.error());
    }

    // 3. Parse all records after the header
    return parseRecords(*data, *header);
}

std::expected<void, JournalError> CommandJournal::truncateToOffset(
    const std::filesystem::path& path, std::uint64_t offset) {
    /* Truncates the journal file to offset to discard an incomplete tail record. */
    const int fd = ::open(path.c_str(), O_WRONLY);
    if (fd == invalid_fd) {
        return std::unexpected(makeSystemError("open", errno));
    }
    const int result = ::ftruncate(fd, static_cast<off_t>(offset));
    const int error_number = errno;
    ::close(fd);
    if (result != 0) {
        return std::unexpected(makeSystemError("ftruncate", error_number));
    }
    return {};
}

std::vector<matching_core::TradeEvent> replayIntoEngine(
    const ReplayResult& replay, matching_core::MatchingState& state) {
    /* Registers journal header symbols and replays each record with stored seq/timestamp.
     * Collects and returns all TradeEvents generated during replay. */

    // 1. Register symbols from the journal header
    for (const matching_core::SymbolId symbol : replay.symbols) {
        state.addSymbol(symbol);
    }

    // 2. Apply each command exhaustively in exact journal order without a clock
    std::vector<matching_core::TradeEvent> trades;
    for (const JournalRecord& record : replay.records) {
        std::visit(
            Overloaded{
                [&](const matching_core::AddOrderCommand& command) {
                    const auto result = matching_core::MatchingEngine::addOrder(
                        state, command, record.sequence, record.timestamp);
                    trades.insert(trades.end(), result.trades.begin(),
                                  result.trades.end());
                },
                [&](const matching_core::CancelOrderCommand& command) {
                    matching_core::MatchingEngine::cancelOrder(
                        state, command, record.sequence, record.timestamp);
                },
                [&](const matching_core::ModifyOrderCommand& command) {
                    const auto result =
                        matching_core::MatchingEngine::modifyOrder(
                            state, command, record.sequence, record.timestamp);
                    trades.insert(trades.end(), result.trades.begin(),
                                  result.trades.end());
                },
            },
            record.command);
    }

    return trades;
}

std::uint64_t hashTrades(const std::vector<matching_core::TradeEvent>& trades) {
    /* Computes a deterministic FNV-1a 64-bit hash over all trade fields. */
    std::uint64_t hash = 14695981039346656037ULL;
    for (const matching_core::TradeEvent& trade : trades) {
        hashU64(hash, trade.symbol);
        hashU64(hash, trade.buyer_trader_id);
        hashU64(hash, trade.buyer_order_id);
        hashU64(hash, trade.seller_trader_id);
        hashU64(hash, trade.seller_order_id);
        hashU64(hash, std::bit_cast<std::uint64_t>(trade.price));
        hashU64(hash, trade.quantity);
        hashU64(hash, trade.sequence);
        hashU64(hash, trade.timestamp);
    }
    return hash;
}

}  // namespace stock_exchange::journal

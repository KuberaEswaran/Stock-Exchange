#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <vector>

#include <stock_exchange/journal/journal_record.hpp>

namespace stock_exchange::journal {

// Append-only command journal using POSIX write() before returning success.
// Targets process-crash recovery only; does NOT promise power-loss durability.
//
// Write flow:  open() -> append() -> [sync()] -> close()
// Replay flow: readAll() -> [truncateToOffset()] -> replayIntoEngine() -> [hashTrades()]
class CommandJournal {
public:
    ~CommandJournal();
    CommandJournal(const CommandJournal&) = delete;
    CommandJournal& operator=(const CommandJournal&) = delete;
    CommandJournal(CommandJournal&& other) noexcept;
    CommandJournal& operator=(CommandJournal&& other) noexcept;

    // --- Write flow (live orders) ---

    static std::expected<CommandJournal, JournalError> open(
        const std::filesystem::path& path,
        const std::vector<matching_core::SymbolId>& symbols);

    // Hands the full record to the OS via write(); does not call fsync().
    std::expected<void, JournalError> append(const JournalRecord& record);

    // Explicit fsync() for separate durability-cost measurement.
    std::expected<void, JournalError> sync();

    void close() noexcept;

    // --- Replay flow (restart / recovery) ---

    static std::expected<ReplayResult, JournalError> readAll(
        const std::filesystem::path& path);

    static std::expected<void, JournalError> truncateToOffset(
        const std::filesystem::path& path, std::uint64_t offset);

private:
    explicit CommandJournal(int file_descriptor);

    int file_descriptor_{-1};
};

// --- Replay flow (restart / recovery) ---

// Replays header symbols and records into state using stored sequence and timestamp.
std::vector<matching_core::TradeEvent> replayIntoEngine(
    const ReplayResult& replay, matching_core::MatchingState& state);

// FNV-1a 64-bit hash for comparing live and replayed trade outputs.
std::uint64_t hashTrades(const std::vector<matching_core::TradeEvent>& trades);

}  // namespace stock_exchange::journal

#pragma once

#include <expected>
#include <filesystem>
#include <vector>

#include <stock_exchange/journal/command_journal.hpp>

namespace stock_exchange::journal {

// Startup recovery coordinator (targets process-crash recovery, not power loss).
//
// Recovery flow:
//   readAll() -> [ENOENT: create fresh journal]
//             -> verify symbols -> [truncate bad tail] -> open() -> replayIntoEngine()

struct RecoveryResult {
    CommandJournal journal;
    matching_core::SeqNo next_sequence{1};
    std::vector<matching_core::TradeEvent> replayed_trades;
    bool truncated_tail{false};
};

// Recovers matching state from path (or creates a new journal if missing).
// On error, leaves state untouched.
std::expected<RecoveryResult, JournalError> recoverJournalAndState(
    const std::filesystem::path& path,
    const std::vector<matching_core::SymbolId>& symbols,
    matching_core::MatchingState& state);

}  // namespace stock_exchange::journal

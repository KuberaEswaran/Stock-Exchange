#include <stock_exchange/journal/journal_recovery.hpp>

#include <cerrno>
#include <utility>

namespace stock_exchange::journal {
namespace {

// --- Recovery flow helpers ---

matching_core::SeqNo nextSequenceAfterReplay(const ReplayResult& replay) {
    /* Returns 1 for an empty journal, otherwise one past the last replayed sequence. */
    if (replay.records.empty()) {
        return 1;
    }
    return replay.records.back().sequence + 1;
}

std::expected<RecoveryResult, JournalError> initializeFreshJournal(
    const std::filesystem::path& path,
    const std::vector<matching_core::SymbolId>& symbols,
    matching_core::MatchingState& state) {
    /* Creates a new journal file, registers symbols in state, and starts at seq 1. */
    auto journal = CommandJournal::open(path, symbols);
    if (!journal.has_value()) {
        return std::unexpected(journal.error());
    }
    for (const matching_core::SymbolId symbol : symbols) {
        state.addSymbol(symbol);
    }
    return RecoveryResult{
        .journal = std::move(*journal),
        .next_sequence = 1,
        .replayed_trades = {},
        .truncated_tail = false,
    };
}

}  // namespace

// --- Recovery flow ---

std::expected<RecoveryResult, JournalError> recoverJournalAndState(
    const std::filesystem::path& path,
    const std::vector<matching_core::SymbolId>& symbols,
    matching_core::MatchingState& state) {
    /* Loads, validates, truncates any incomplete tail, reopens for append, and replays.
     * Leaves state untouched if reading, validation, truncation, or reopen fails. */

    // 1. Read existing journal; ENOENT means fresh boot
    const auto replay = CommandJournal::readAll(path);
    if (!replay.has_value()) {
        if (replay.error().error_number == ENOENT) {
            return initializeFreshJournal(path, symbols, state);
        }
        return std::unexpected(replay.error());
    }

    // 2. Verify symbol table matches before modifying disk or state
    if (replay->symbols != symbols) {
        return std::unexpected(JournalError{
            .operation = "recover",
            .error_number = 0,
            .message = "journal symbol table does not match configured symbols",
        });
    }

    // 3. Discard an incomplete tail record so subsequent appends stay valid
    if (replay->truncated_tail) {
        const auto truncated =
            CommandJournal::truncateToOffset(path, replay->valid_end_offset);
        if (!truncated.has_value()) {
            return std::unexpected(truncated.error());
        }
    }

    // 4. Reopen cleanly at EOF before mutating in-memory matching state
    auto journal = CommandJournal::open(path, symbols);
    if (!journal.has_value()) {
        return std::unexpected(journal.error());
    }

    // 5. Rebuild matching state deterministically using stored sequence and timestamp
    std::vector<matching_core::TradeEvent> replayed_trades =
        replayIntoEngine(*replay, state);

    return RecoveryResult{
        .journal = std::move(*journal),
        .next_sequence = nextSequenceAfterReplay(*replay),
        .replayed_trades = std::move(replayed_trades),
        .truncated_tail = replay->truncated_tail,
    };
}

}  // namespace stock_exchange::journal

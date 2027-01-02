#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <variant>
#include <vector>

#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <stock_exchange/journal/journal_recovery.hpp>
#include <stock_exchange/sequencer/sequencer.hpp>

namespace stock_exchange::journal {
namespace {

class TempJournalFile {
public:
    explicit TempJournalFile(const std::string& name)
        : path_(std::filesystem::temp_directory_path() /
                ("stock_exchange_recovery_test_" + name + "_" +
                 std::to_string(::getpid()) + ".sejl")) {
        /* Removes any leftover file from a previous test run. */
        std::filesystem::remove(path_);
    }

    ~TempJournalFile() {
        /* Cleans up the temporary journal file after the test finishes. */
        std::filesystem::remove(path_);
    }

    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

std::vector<std::uint8_t> readBytes(const std::filesystem::path& path) {
    /* Reads all raw bytes from path for corruption and truncation tests. */
    std::ifstream input(path, std::ios::binary);
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(input),
                                     std::istreambuf_iterator<char>());
}

void writeBytes(const std::filesystem::path& path,
                const std::vector<std::uint8_t>& bytes) {
    /* Overwrites path with raw bytes for corruption and truncation tests. */
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output.write(reinterpret_cast<const char*>(bytes.data()),
                 static_cast<std::streamsize>(bytes.size()));
}

bool appendAndApplyAdd(CommandJournal& journal,
                       sequencer::Sequencer& seq,
                       matching_core::MatchingState& state,
                       const matching_core::AddOrderCommand& command,
                       std::vector<matching_core::TradeEvent>& trades) {
    /* Stamps, journals, and applies one AddOrder command in live order. */
    const auto stamp = seq.nextStamp();
    if (!journal.append(JournalRecord{
            .sequence = stamp.sequence,
            .timestamp = stamp.timestamp,
            .command = command,
        })) {
        return false;
    }
    const auto result = matching_core::MatchingEngine::addOrder(
        state, command, stamp.sequence, stamp.timestamp);
    trades.insert(trades.end(), result.trades.begin(), result.trades.end());
    return true;
}

bool appendAndApplyCancel(CommandJournal& journal,
                          sequencer::Sequencer& seq,
                          matching_core::MatchingState& state,
                          const matching_core::CancelOrderCommand& command) {
    /* Stamps, journals, and applies one CancelOrder command in live order. */
    const auto stamp = seq.nextStamp();
    if (!journal.append(JournalRecord{
            .sequence = stamp.sequence,
            .timestamp = stamp.timestamp,
            .command = command,
        })) {
        return false;
    }
    matching_core::MatchingEngine::cancelOrder(
        state, command, stamp.sequence, stamp.timestamp);
    return true;
}

// Writes the exact workload inside a forked child and waits to be SIGKILL'd.
// Returns the trade hash to the parent through ready_fd before pausing.
void runCrashChild(const std::filesystem::path& journal_path,
                   const std::vector<matching_core::SymbolId>& symbols,
                   int ready_fd) {
    /* Runs live order writes in a separate process and waits for SIGKILL. */
    auto journal = CommandJournal::open(journal_path, symbols);
    if (!journal.has_value()) {
        _exit(1);
    }

    matching_core::MatchingState state;
    for (const auto symbol : symbols) {
        state.addSymbol(symbol);
    }

    // Fixed timestamps keep the test deterministic across runs.
    matching_core::Timestamp next_ts = 5000;
    sequencer::Sequencer seq{1, [&next_ts]() {
        next_ts -= 100;
        return next_ts;
    }};
    std::vector<matching_core::TradeEvent> live_trades;

    // Order 1: trader 1 sells 10 @ 100 (will be partially filled: 4 left)
    if (!appendAndApplyAdd(
            *journal, seq, state,
            {.trader_id = 1,
             .client_order_id = 101,
             .symbol = 1,
             .side = matching_core::Side::sell,
             .type = matching_core::OrderType::limit,
             .price = 100,
             .quantity = 10},
            live_trades)) {
        _exit(2);
    }
    // Order 2: trader 2 sells 5 @ 100 (waits behind order 1 in FIFO queue)
    if (!appendAndApplyAdd(
            *journal, seq, state,
            {.trader_id = 2,
             .client_order_id = 201,
             .symbol = 1,
             .side = matching_core::Side::sell,
             .type = matching_core::OrderType::limit,
             .price = 100,
             .quantity = 5},
            live_trades)) {
        _exit(3);
    }
    // Order 3: trader 3 buys 6 @ 100 (partially fills order 1; leaves 4 open)
    if (!appendAndApplyAdd(
            *journal, seq, state,
            {.trader_id = 3,
             .client_order_id = 301,
             .symbol = 1,
             .side = matching_core::Side::buy,
             .type = matching_core::OrderType::limit,
             .price = 100,
             .quantity = 6},
            live_trades)) {
        _exit(4);
    }
    // Order 4: trader 2 buys 3 @ 90 then cancels (ID (2, 202) must stay reserved)
    if (!appendAndApplyAdd(
            *journal, seq, state,
            {.trader_id = 2,
             .client_order_id = 202,
             .symbol = 1,
             .side = matching_core::Side::buy,
             .type = matching_core::OrderType::limit,
             .price = 90,
             .quantity = 3},
            live_trades)) {
        _exit(5);
    }
    if (!appendAndApplyCancel(
            *journal, seq, state, {.trader_id = 2, .order_id = 4})) {
        _exit(6);
    }

    const std::uint64_t trade_hash = hashTrades(live_trades);
    if (::write(ready_fd, &trade_hash, sizeof(trade_hash)) !=
        static_cast<ssize_t>(sizeof(trade_hash))) {
        _exit(7);
    }
    ::close(ready_fd);

    // Stay alive without calling exit()/destructors until parent sends SIGKILL.
    while (true) {
        ::pause();
    }
}

bool waitForChildHash(int read_fd, std::uint64_t& trade_hash) {
    /* Waits with a finite timeout for the child process to send its trade hash. */
    struct pollfd descriptor{
        .fd = read_fd,
        .events = POLLIN,
        .revents = 0,
    };
    const int ready = ::poll(&descriptor, 1, 5000);
    if (ready <= 0) {
        return false;
    }
    return ::read(read_fd, &trade_hash, sizeof(trade_hash)) ==
           static_cast<ssize_t>(sizeof(trade_hash));
}

TEST(RecoveryTest, FreshBootCreatesJournalAndStartsAtSequenceOne) {
    TempJournalFile temp{"fresh_boot"};
    const std::vector<matching_core::SymbolId> symbols{1, 2};
    matching_core::MatchingState state;

    auto recovered = recoverJournalAndState(temp.path(), symbols, state);

    ASSERT_TRUE(recovered.has_value());
    EXPECT_EQ(recovered->next_sequence, 1);
    EXPECT_TRUE(recovered->replayed_trades.empty());
    EXPECT_FALSE(recovered->truncated_tail);
    EXPECT_TRUE(std::filesystem::exists(temp.path()));

    // Registered symbols accept new orders immediately.
    const auto add_result = matching_core::MatchingEngine::addOrder(
        state,
        {.trader_id = 1,
         .client_order_id = 1,
         .symbol = 1,
         .side = matching_core::Side::buy,
         .type = matching_core::OrderType::limit,
         .price = 100,
         .quantity = 2},
        1, 1000);
    EXPECT_TRUE(std::holds_alternative<matching_core::AcceptedEvent>(
        add_result.outcome));
}

TEST(RecoveryTest, SigkillPreservesBookQueueOwnershipAndReservesIds) {
    TempJournalFile temp{"sigkill"};
    const std::vector<matching_core::SymbolId> symbols{1};

    int pipe_fds[2]{-1, -1};
    ASSERT_EQ(::pipe(pipe_fds), 0);

    const pid_t child_pid = ::fork();
    ASSERT_GE(child_pid, 0);
    if (child_pid == 0) {
        ::close(pipe_fds[0]);
        runCrashChild(temp.path(), symbols, pipe_fds[1]);
        _exit(99);
    }

    ::close(pipe_fds[1]);
    std::uint64_t live_trade_hash = 0;
    const bool got_hash = waitForChildHash(pipe_fds[0], live_trade_hash);
    ::close(pipe_fds[0]);

    ASSERT_EQ(::kill(child_pid, SIGKILL), 0);
    int child_status = 0;
    ASSERT_EQ(::waitpid(child_pid, &child_status, 0), child_pid);
    ASSERT_TRUE(got_hash);
    EXPECT_TRUE(WIFSIGNALED(child_status));
    EXPECT_EQ(WTERMSIG(child_status), SIGKILL);

    // 1. Recover state and confirm trade hash, sequence, and resting order match
    matching_core::MatchingState recovered_state;
    auto recovered =
        recoverJournalAndState(temp.path(), symbols, recovered_state);
    ASSERT_TRUE(recovered.has_value());
    EXPECT_FALSE(recovered->truncated_tail);
    EXPECT_EQ(recovered->next_sequence, 6);
    EXPECT_EQ(hashTrades(recovered->replayed_trades), live_trade_hash);

    const auto best_ask = recovered_state.bestOrder(1, matching_core::Side::sell);
    ASSERT_TRUE(best_ask.has_value());
    EXPECT_EQ(best_ask->order.order_id, 1);
    EXPECT_EQ(best_ask->remaining_quantity, 4);

    // 2. Retrying open, filled, or cancelled (TraderId, ClientOrderId) is rejected
    sequencer::Sequencer seq{recovered->next_sequence, []() { return 9000; }};
    for (const auto& [trader_id, client_order_id] :
         std::vector<std::pair<matching_core::TraderId,
                               matching_core::ClientOrderId>>{
             {1, 101},  // open (partially filled)
             {3, 301},  // fully filled
             {2, 202},  // cancelled
         }) {
        const auto stamp = seq.nextStamp();
        const auto retry = matching_core::MatchingEngine::addOrder(
            recovered_state,
            {.trader_id = trader_id,
             .client_order_id = client_order_id,
             .symbol = 1,
             .side = matching_core::Side::buy,
             .type = matching_core::OrderType::limit,
             .price = 100,
             .quantity = 1},
            stamp.sequence, stamp.timestamp);
        ASSERT_TRUE(std::holds_alternative<matching_core::RejectedEvent>(
            retry.outcome));
        EXPECT_EQ(std::get<matching_core::RejectedEvent>(retry.outcome).reason,
                  matching_core::AddOrderError::duplicate_client_order_id);
    }

    // 3. New order continues engine OrderId allocation without reuse (next is 5)
    const auto new_order_stamp = seq.nextStamp();
    const matching_core::AddOrderCommand new_order{
        .trader_id = 4,
        .client_order_id = 401,
        .symbol = 1,
        .side = matching_core::Side::buy,
        .type = matching_core::OrderType::limit,
        .price = 95,
        .quantity = 2,
    };
    ASSERT_TRUE(recovered->journal.append(JournalRecord{
        .sequence = new_order_stamp.sequence,
        .timestamp = new_order_stamp.timestamp,
        .command = new_order,
    }));
    const auto accepted = matching_core::MatchingEngine::addOrder(
        recovered_state, new_order, new_order_stamp.sequence,
        new_order_stamp.timestamp);
    ASSERT_TRUE(std::holds_alternative<matching_core::AcceptedEvent>(
        accepted.outcome));
    EXPECT_EQ(std::get<matching_core::AcceptedEvent>(accepted.outcome).order_id,
              5);

    // 4. Non-owner cancel fails; owning trader cancel exposes FIFO order 2 behind order 1
    const auto bad_cancel = matching_core::MatchingEngine::cancelOrder(
        recovered_state, {.trader_id = 2, .order_id = 1}, 20, 9100);
    ASSERT_TRUE(std::holds_alternative<matching_core::CancelRejectedEvent>(
        bad_cancel.outcome));
    EXPECT_EQ(
        std::get<matching_core::CancelRejectedEvent>(bad_cancel.outcome).reason,
        matching_core::CancelOrderError::wrong_owner);

    const auto owner_cancel = matching_core::MatchingEngine::cancelOrder(
        recovered_state, {.trader_id = 1, .order_id = 1}, 21, 9200);
    ASSERT_TRUE(std::holds_alternative<matching_core::CancelledEvent>(
        owner_cancel.outcome));
    const auto next_ask = recovered_state.bestOrder(1, matching_core::Side::sell);
    ASSERT_TRUE(next_ask.has_value());
    EXPECT_EQ(next_ask->order.order_id, 2);
    EXPECT_EQ(next_ask->remaining_quantity, 5);

    // 5. Post-recovery append survives a second recovery
    recovered->journal.close();
    matching_core::MatchingState second_state;
    auto second = recoverJournalAndState(temp.path(), symbols, second_state);
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(second->next_sequence, new_order_stamp.sequence + 1);
    EXPECT_TRUE(second_state.orderRecord(5).has_value());
}

TEST(RecoveryTest, IncompleteTailTruncatesAndAllowsCleanSubsequentAppend) {
    TempJournalFile temp{"incomplete_tail"};
    const std::vector<matching_core::SymbolId> symbols{1};

    auto journal = CommandJournal::open(temp.path(), symbols);
    ASSERT_TRUE(journal.has_value());
    ASSERT_TRUE(journal->append(JournalRecord{
        .sequence = 1,
        .timestamp = 100,
        .command = matching_core::AddOrderCommand{
            .trader_id = 1,
            .client_order_id = 1,
            .symbol = 1,
            .side = matching_core::Side::buy,
            .type = matching_core::OrderType::limit,
            .price = 100,
            .quantity = 5,
        },
    }));
    ASSERT_TRUE(journal->append(JournalRecord{
        .sequence = 2,
        .timestamp = 200,
        .command = matching_core::CancelOrderCommand{
            .trader_id = 1,
            .order_id = 1,
        },
    }));
    journal->close();

    auto raw = readBytes(temp.path());
    raw.resize(raw.size() - 6);
    writeBytes(temp.path(), raw);

    matching_core::MatchingState state;
    auto recovered = recoverJournalAndState(temp.path(), symbols, state);
    ASSERT_TRUE(recovered.has_value());
    EXPECT_TRUE(recovered->truncated_tail);
    EXPECT_EQ(recovered->next_sequence, 2);
    EXPECT_TRUE(state.bestOrder(1, matching_core::Side::buy).has_value());

    // Appending after truncation must produce a clean, readable journal.
    ASSERT_TRUE(recovered->journal.append(JournalRecord{
        .sequence = recovered->next_sequence,
        .timestamp = 300,
        .command = matching_core::CancelOrderCommand{
            .trader_id = 1,
            .order_id = 1,
        },
    }));
    recovered->journal.close();

    const auto after_append = CommandJournal::readAll(temp.path());
    ASSERT_TRUE(after_append.has_value());
    EXPECT_FALSE(after_append->truncated_tail);
    EXPECT_EQ(after_append->records.size(), 2);
}

TEST(RecoveryTest, MidFileCorruptionReturnsErrorAndLeavesStateUntouched) {
    TempJournalFile temp{"mid_corrupt"};
    const std::vector<matching_core::SymbolId> symbols{1};

    auto journal = CommandJournal::open(temp.path(), symbols);
    ASSERT_TRUE(journal.has_value());
    ASSERT_TRUE(journal->append(JournalRecord{
        .sequence = 1,
        .timestamp = 100,
        .command = matching_core::AddOrderCommand{
            .trader_id = 1,
            .client_order_id = 1,
            .symbol = 1,
            .side = matching_core::Side::buy,
            .type = matching_core::OrderType::limit,
            .price = 100,
            .quantity = 5,
        },
    }));
    ASSERT_TRUE(journal->append(JournalRecord{
        .sequence = 2,
        .timestamp = 200,
        .command = matching_core::CancelOrderCommand{
            .trader_id = 1,
            .order_id = 1,
        },
    }));
    journal->close();

    auto raw = readBytes(temp.path());
    raw[20] ^= 0xFF;
    writeBytes(temp.path(), raw);

    matching_core::MatchingState state;
    const auto recovered = recoverJournalAndState(temp.path(), symbols, state);
    EXPECT_FALSE(recovered.has_value());
    EXPECT_FALSE(state.orderRecord(1).has_value());
}

TEST(RecoveryTest, SymbolMismatchReturnsErrorAndLeavesStateUntouched) {
    TempJournalFile temp{"symbol_mismatch"};

    auto journal = CommandJournal::open(temp.path(), {1, 2});
    ASSERT_TRUE(journal.has_value());
    journal->close();

    matching_core::MatchingState state;
    const auto recovered = recoverJournalAndState(temp.path(), {1, 3}, state);
    EXPECT_FALSE(recovered.has_value());
    EXPECT_FALSE(state.bestOrder(1, matching_core::Side::buy).has_value());
}

TEST(RecoveryTest, ExistingEmptyFileReturnsErrorInsteadOfOverwriting) {
    TempJournalFile temp{"empty_file"};
    writeBytes(temp.path(), {});

    matching_core::MatchingState state;
    const auto recovered = recoverJournalAndState(temp.path(), {1}, state);
    EXPECT_FALSE(recovered.has_value());
}

}  // namespace
}  // namespace stock_exchange::journal

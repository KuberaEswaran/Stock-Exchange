#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <variant>
#include <vector>

#include <stock_exchange/journal/command_journal.hpp>
#include <stock_exchange/journal/journal_record.hpp>
#include <stock_exchange/sequencer/sequencer.hpp>

namespace stock_exchange::journal {
namespace {

class TempJournalPath {
public:
    explicit TempJournalPath(const std::string& name)
        : path_(std::filesystem::temp_directory_path() /
                ("stock_exchange_journal_test_" + name + ".sejl")) {
        /* Removes any leftover file before the test starts. */
        std::filesystem::remove(path_);
    }

    ~TempJournalPath() {
        /* Cleans up the temporary journal file after the test completes. */
        std::filesystem::remove(path_);
    }

    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

std::vector<std::uint8_t> readRawBytes(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(input),
                                     std::istreambuf_iterator<char>());
}

void writeRawBytes(const std::filesystem::path& path,
                   const std::vector<std::uint8_t>& bytes) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output.write(reinterpret_cast<const char*>(bytes.data()),
                 static_cast<std::streamsize>(bytes.size()));
}

TEST(JournalTest, EncodeDecodeRoundTripForAllCommandTypes) {
    const JournalRecord add_record{
        .sequence = 1,
        .timestamp = 10001,
        .command = matching_core::AddOrderCommand{
            .trader_id = 7,
            .client_order_id = 42,
            .symbol = 1,
            .side = matching_core::Side::buy,
            .type = matching_core::OrderType::limit,
            .price = -50,
            .quantity = 12,
        },
    };
    const JournalRecord cancel_record{
        .sequence = 2,
        .timestamp = 10002,
        .command = matching_core::CancelOrderCommand{
            .trader_id = 7,
            .order_id = 1,
        },
    };
    const JournalRecord modify_record{
        .sequence = 3,
        .timestamp = 10003,
        .command = matching_core::ModifyOrderCommand{
            .trader_id = 9,
            .order_id = 2,
            .symbol = 2,
            .side = matching_core::Side::sell,
            .new_price = 105,
            .new_total_quantity = 20,
        },
    };

    const auto decoded_add =
        decodeJournalRecord(encodeJournalRecord(add_record));
    ASSERT_TRUE(decoded_add.has_value());
    EXPECT_EQ(decoded_add->sequence, 1);
    EXPECT_EQ(decoded_add->timestamp, 10001);
    ASSERT_TRUE(std::holds_alternative<matching_core::AddOrderCommand>(
        decoded_add->command));
    const auto& add =
        std::get<matching_core::AddOrderCommand>(decoded_add->command);
    EXPECT_EQ(add.trader_id, 7);
    EXPECT_EQ(add.client_order_id, 42);
    EXPECT_EQ(add.symbol, 1);
    EXPECT_EQ(add.side, matching_core::Side::buy);
    EXPECT_EQ(add.type, matching_core::OrderType::limit);
    EXPECT_EQ(add.price, -50);
    EXPECT_EQ(add.quantity, 12);

    const auto decoded_cancel =
        decodeJournalRecord(encodeJournalRecord(cancel_record));
    ASSERT_TRUE(decoded_cancel.has_value());
    EXPECT_EQ(decoded_cancel->sequence, 2);
    EXPECT_EQ(decoded_cancel->timestamp, 10002);
    ASSERT_TRUE(std::holds_alternative<matching_core::CancelOrderCommand>(
        decoded_cancel->command));
    const auto& cancel =
        std::get<matching_core::CancelOrderCommand>(decoded_cancel->command);
    EXPECT_EQ(cancel.trader_id, 7);
    EXPECT_EQ(cancel.order_id, 1);

    const auto decoded_modify =
        decodeJournalRecord(encodeJournalRecord(modify_record));
    ASSERT_TRUE(decoded_modify.has_value());
    EXPECT_EQ(decoded_modify->sequence, 3);
    EXPECT_EQ(decoded_modify->timestamp, 10003);
    ASSERT_TRUE(std::holds_alternative<matching_core::ModifyOrderCommand>(
        decoded_modify->command));
    const auto& modify =
        std::get<matching_core::ModifyOrderCommand>(decoded_modify->command);
    EXPECT_EQ(modify.trader_id, 9);
    EXPECT_EQ(modify.order_id, 2);
    EXPECT_EQ(modify.symbol, 2);
    EXPECT_EQ(modify.side, matching_core::Side::sell);
    EXPECT_EQ(modify.new_price, 105);
    EXPECT_EQ(modify.new_total_quantity, 20);
}

TEST(JournalTest, DecodeRejectsFlippedBitWithCrcMismatch) {
    const JournalRecord record{
        .sequence = 1,
        .timestamp = 500,
        .command = matching_core::CancelOrderCommand{
            .trader_id = 3,
            .order_id = 99,
        },
    };
    auto encoded = encodeJournalRecord(record);
    encoded[20] ^= 0x01;

    const auto decoded = decodeJournalRecord(encoded);
    ASSERT_FALSE(decoded.has_value());
    EXPECT_NE(decoded.error().message.find("CRC"), std::string::npos);
}

TEST(JournalTest, AppendAndReadAllPreservesSymbolsAndRecords) {
    TempJournalPath temp{"roundtrip"};
    const std::vector<matching_core::SymbolId> symbols{1, 2};

    auto journal = CommandJournal::open(temp.path(), symbols);
    ASSERT_TRUE(journal.has_value());
    ASSERT_TRUE(journal->append(JournalRecord{
        .sequence = 1,
        .timestamp = 100,
        .command = matching_core::AddOrderCommand{
            .trader_id = 1,
            .client_order_id = 10,
            .symbol = 1,
            .side = matching_core::Side::buy,
            .type = matching_core::OrderType::limit,
            .price = 100,
            .quantity = 5,
        },
    }));
    ASSERT_TRUE(journal->append(JournalRecord{
        .sequence = 2,
        .timestamp = 100,
        .command = matching_core::CancelOrderCommand{
            .trader_id = 1,
            .order_id = 1,
        },
    }));
    journal->close();

    const auto replay = CommandJournal::readAll(temp.path());
    ASSERT_TRUE(replay.has_value());
    EXPECT_EQ(replay->symbols, symbols);
    EXPECT_EQ(replay->records.size(), 2);
    EXPECT_FALSE(replay->truncated_tail);
}

TEST(JournalTest, OpenRejectsMismatchedSymbolTable) {
    TempJournalPath temp{"symbol_mismatch"};

    auto first = CommandJournal::open(temp.path(), {1, 2});
    ASSERT_TRUE(first.has_value());
    first->close();

    auto second = CommandJournal::open(temp.path(), {1, 3});
    EXPECT_FALSE(second.has_value());
}

TEST(JournalTest, ReadAllFlagsIncompleteTailAndPreservesEarlierRecords) {
    TempJournalPath temp{"truncated_tail"};
    const std::vector<matching_core::SymbolId> symbols{1};

    auto journal = CommandJournal::open(temp.path(), symbols);
    ASSERT_TRUE(journal.has_value());
    const JournalRecord first{
        .sequence = 1,
        .timestamp = 10,
        .command = matching_core::CancelOrderCommand{
            .trader_id = 1,
            .order_id = 1,
        },
    };
    ASSERT_TRUE(journal->append(first));
    const JournalRecord second{
        .sequence = 2,
        .timestamp = 20,
        .command = matching_core::CancelOrderCommand{
            .trader_id = 2,
            .order_id = 2,
        },
    };
    ASSERT_TRUE(journal->append(second));
    journal->close();

    // Chop the last 5 bytes off the second record.
    auto raw = readRawBytes(temp.path());
    raw.resize(raw.size() - 5);
    writeRawBytes(temp.path(), raw);

    const auto replay = CommandJournal::readAll(temp.path());
    ASSERT_TRUE(replay.has_value());
    ASSERT_EQ(replay->records.size(), 1);
    EXPECT_EQ(replay->records[0].sequence, 1);
    EXPECT_TRUE(replay->truncated_tail);

    ASSERT_TRUE(
        CommandJournal::truncateToOffset(temp.path(), replay->valid_end_offset));
    const auto after_truncate = CommandJournal::readAll(temp.path());
    ASSERT_TRUE(after_truncate.has_value());
    EXPECT_EQ(after_truncate->records.size(), 1);
    EXPECT_FALSE(after_truncate->truncated_tail);
}

TEST(JournalTest, ReadAllErrorsOnMidFileCorruption) {
    TempJournalPath temp{"mid_corrupt"};
    auto journal = CommandJournal::open(temp.path(), {1});
    ASSERT_TRUE(journal.has_value());
    ASSERT_TRUE(journal->append(JournalRecord{
        .sequence = 1,
        .timestamp = 10,
        .command = matching_core::CancelOrderCommand{
            .trader_id = 1,
            .order_id = 1,
        },
    }));
    ASSERT_TRUE(journal->append(JournalRecord{
        .sequence = 2,
        .timestamp = 20,
        .command = matching_core::CancelOrderCommand{
            .trader_id = 2,
            .order_id = 2,
        },
    }));
    journal->close();

    // Flip one byte inside the first record (file header is 12 + 4 = 16 bytes).
    auto raw = readRawBytes(temp.path());
    raw[20] ^= 0xFF;
    writeRawBytes(temp.path(), raw);

    const auto replay = CommandJournal::readAll(temp.path());
    EXPECT_FALSE(replay.has_value());
}

TEST(JournalTest, AppendAfterCloseReturnsError) {
    TempJournalPath temp{"append_fail"};
    auto journal = CommandJournal::open(temp.path(), {1});
    ASSERT_TRUE(journal.has_value());
    journal->close();

    const auto result = journal->append(JournalRecord{
        .sequence = 1,
        .timestamp = 10,
        .command = matching_core::CancelOrderCommand{
            .trader_id = 1,
            .order_id = 1,
        },
    });
    EXPECT_FALSE(result.has_value());
}

TEST(JournalTest, ReplayMatchesLiveTradeHashAndOrderState) {
    TempJournalPath temp{"live_vs_replay"};
    const std::vector<matching_core::SymbolId> symbols{1};

    auto journal = CommandJournal::open(temp.path(), symbols);
    ASSERT_TRUE(journal.has_value());

    matching_core::MatchingState live_state;
    ASSERT_TRUE(live_state.addSymbol(1));

    // Deliberately jitter timestamps out of order to prove sequence drives priority.
    const std::vector<matching_core::Timestamp> timestamps{5000, 4000, 3000,
                                                           2000, 1000};
    std::size_t ts_index = 0;
    sequencer::Sequencer seq{1, [&timestamps, &ts_index]() {
        return timestamps[ts_index++];
    }};

    std::vector<matching_core::TradeEvent> live_trades;
    auto runAdd = [&](const matching_core::AddOrderCommand& command) {
        const auto stamp = seq.nextStamp();
        ASSERT_TRUE(journal->append(JournalRecord{
            .sequence = stamp.sequence,
            .timestamp = stamp.timestamp,
            .command = command,
        }));
        const auto result = matching_core::MatchingEngine::addOrder(
            live_state, command, stamp.sequence, stamp.timestamp);
        live_trades.insert(live_trades.end(), result.trades.begin(),
                           result.trades.end());
    };
    auto runModify = [&](const matching_core::ModifyOrderCommand& command) {
        const auto stamp = seq.nextStamp();
        ASSERT_TRUE(journal->append(JournalRecord{
            .sequence = stamp.sequence,
            .timestamp = stamp.timestamp,
            .command = command,
        }));
        const auto result = matching_core::MatchingEngine::modifyOrder(
            live_state, command, stamp.sequence, stamp.timestamp);
        live_trades.insert(live_trades.end(), result.trades.begin(),
                           result.trades.end());
    };
    auto runCancel = [&](const matching_core::CancelOrderCommand& command) {
        const auto stamp = seq.nextStamp();
        ASSERT_TRUE(journal->append(JournalRecord{
            .sequence = stamp.sequence,
            .timestamp = stamp.timestamp,
            .command = command,
        }));
        matching_core::MatchingEngine::cancelOrder(
            live_state, command, stamp.sequence, stamp.timestamp);
    };

    runAdd({.trader_id = 1,
            .client_order_id = 1,
            .symbol = 1,
            .side = matching_core::Side::sell,
            .type = matching_core::OrderType::limit,
            .price = 100,
            .quantity = 5});
    runAdd({.trader_id = 2,
            .client_order_id = 1,
            .symbol = 1,
            .side = matching_core::Side::sell,
            .type = matching_core::OrderType::limit,
            .price = 100,
            .quantity = 7});
    runAdd({.trader_id = 3,
            .client_order_id = 1,
            .symbol = 1,
            .side = matching_core::Side::buy,
            .type = matching_core::OrderType::limit,
            .price = 100,
            .quantity = 6});
    runModify({.trader_id = 2,
               .order_id = 2,
               .symbol = 1,
               .side = matching_core::Side::sell,
               .new_price = 99,
               .new_total_quantity = 7});
    runCancel({.trader_id = 2, .order_id = 2});
    journal->close();

    const auto replay = CommandJournal::readAll(temp.path());
    ASSERT_TRUE(replay.has_value());
    EXPECT_FALSE(replay->truncated_tail);

    matching_core::MatchingState replay_state;
    const auto replayed_trades = replayIntoEngine(*replay, replay_state);

    EXPECT_EQ(replayed_trades.size(), live_trades.size());
    EXPECT_EQ(hashTrades(replayed_trades), hashTrades(live_trades));

    for (const matching_core::OrderId id : {1ULL, 2ULL, 3ULL}) {
        const auto live_rec = live_state.orderRecord(id);
        const auto replay_rec = replay_state.orderRecord(id);
        ASSERT_EQ(live_rec.has_value(), replay_rec.has_value());
        EXPECT_EQ(live_rec->filled_quantity, replay_rec->filled_quantity);
        EXPECT_EQ(live_rec->open_quantity, replay_rec->open_quantity);
        EXPECT_EQ(live_rec->cancelled_quantity, replay_rec->cancelled_quantity);
        EXPECT_EQ(live_rec->status, replay_rec->status);
    }
}

TEST(JournalTest, MeasuresWriteOnlyVsFsyncCostSeparately) {
    constexpr int record_count = 50;
    const JournalRecord sample{
        .sequence = 1,
        .timestamp = 1000,
        .command = matching_core::AddOrderCommand{
            .trader_id = 1,
            .client_order_id = 1,
            .symbol = 1,
            .side = matching_core::Side::buy,
            .type = matching_core::OrderType::limit,
            .price = 100,
            .quantity = 1,
        },
    };

    TempJournalPath write_only_path{"bench_write_only"};
    auto write_only = CommandJournal::open(write_only_path.path(), {1});
    ASSERT_TRUE(write_only.has_value());
    const auto write_start = std::chrono::steady_clock::now();
    for (int i = 0; i < record_count; ++i) {
        ASSERT_TRUE(write_only->append(sample));
    }
    const auto write_us = std::chrono::duration_cast<std::chrono::microseconds>(
                              std::chrono::steady_clock::now() - write_start)
                              .count();
    write_only->close();

    TempJournalPath sync_path{"bench_fsync"};
    auto with_sync = CommandJournal::open(sync_path.path(), {1});
    ASSERT_TRUE(with_sync.has_value());
    const auto sync_start = std::chrono::steady_clock::now();
    for (int i = 0; i < record_count; ++i) {
        ASSERT_TRUE(with_sync->append(sample));
        ASSERT_TRUE(with_sync->sync());
    }
    const auto sync_us = std::chrono::duration_cast<std::chrono::microseconds>(
                             std::chrono::steady_clock::now() - sync_start)
                             .count();
    with_sync->close();

    std::cout << "[journal timing] " << record_count
              << " records write-only=" << write_us
              << " us, write+fsync=" << sync_us << " us\n";
    EXPECT_GE(write_us, 0);
    EXPECT_GE(sync_us, 0);
}

}  // namespace
}  // namespace stock_exchange::journal

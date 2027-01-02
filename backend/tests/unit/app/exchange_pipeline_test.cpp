#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <unistd.h>

#include <stock_exchange/app/exchange_pipeline.hpp>
#include <stock_exchange/journal/command_journal.hpp>
#include <stock_exchange/protocol/messages.hpp>

namespace stock_exchange::app {
namespace {

class TempJournalPath {
public:
    explicit TempJournalPath(const std::string& name)
        : path_(std::filesystem::temp_directory_path() /
                ("stock_exchange_pipeline_test_" + name + "_" +
                 std::to_string(::getpid()) + ".sejl")) {
        /* Removes any leftover file before the test starts. */
        std::filesystem::remove(path_);
    }

    ~TempJournalPath() {
        /* Cleans up the temporary journal file after the test finishes. */
        std::filesystem::remove(path_);
    }

    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

void appendBigEndian(protocol::Frame& out,
                     std::uint64_t value,
                     std::size_t byte_count) {
    /* Appends value in big-endian byte order for building test request frames. */
    for (std::size_t index = 0; index < byte_count; ++index) {
        out.push_back(static_cast<std::uint8_t>(
            value >> ((byte_count - index - 1) * 8U)));
    }
}

protocol::Frame makeAddOrderFrame(std::uint64_t client_msg_seq,
                                  std::uint64_t trader_id,
                                  protocol::WireSide side,
                                  const protocol::TickerBytes& ticker,
                                  std::int64_t price_ticks,
                                  std::uint64_t quantity,
                                  std::uint64_t client_order_id) {
    /* Builds a valid 49-byte revised v1 AddOrder wire frame. */
    protocol::Frame frame;
    appendBigEndian(frame, 47, 2);
    appendBigEndian(frame, 1, 1);
    appendBigEndian(frame, 1, 1);
    appendBigEndian(frame, client_msg_seq, 8);
    appendBigEndian(frame, trader_id, 8);
    appendBigEndian(frame, static_cast<std::uint8_t>(side), 1);
    frame.insert(frame.end(), ticker.begin(), ticker.end());
    appendBigEndian(frame, static_cast<std::uint64_t>(price_ticks), 8);
    appendBigEndian(frame, quantity, 8);
    appendBigEndian(frame, client_order_id, 8);
    return frame;
}

protocol::Frame makeCancelOrderFrame(std::uint64_t client_msg_seq,
                                     std::uint64_t trader_id,
                                     std::uint64_t order_id) {
    /* Builds a valid 28-byte revised v1 CancelOrder wire frame. */
    protocol::Frame frame;
    appendBigEndian(frame, 26, 2);
    appendBigEndian(frame, 4, 1);
    appendBigEndian(frame, 1, 1);
    appendBigEndian(frame, client_msg_seq, 8);
    appendBigEndian(frame, trader_id, 8);
    appendBigEndian(frame, order_id, 8);
    return frame;
}

protocol::Frame makeModifyOrderFrame(std::uint64_t client_msg_seq,
                                     std::uint64_t trader_id,
                                     std::uint64_t order_id,
                                     const protocol::TickerBytes& ticker,
                                     protocol::WireSide side,
                                     std::int64_t new_price_ticks,
                                     std::uint64_t new_total_quantity) {
    /* Builds a valid 49-byte revised v1 ModifyOrder wire frame. */
    protocol::Frame frame;
    appendBigEndian(frame, 47, 2);
    appendBigEndian(frame, 5, 1);
    appendBigEndian(frame, 1, 1);
    appendBigEndian(frame, client_msg_seq, 8);
    appendBigEndian(frame, trader_id, 8);
    appendBigEndian(frame, order_id, 8);
    frame.insert(frame.end(), ticker.begin(), ticker.end());
    appendBigEndian(frame, static_cast<std::uint8_t>(side), 1);
    appendBigEndian(frame, static_cast<std::uint64_t>(new_price_ticks), 8);
    appendBigEndian(frame, new_total_quantity, 8);
    return frame;
}

std::uint64_t readU64(const protocol::Frame& frame, std::size_t offset) {
    /* Reads an 8-byte big-endian unsigned integer from a response frame. */
    std::uint64_t value = 0;
    for (std::size_t index = 0; index < 8; ++index) {
        value = (value << 8U) | frame[offset + index];
    }
    return value;
}

protocol::MessageType readType(const protocol::Frame& frame) {
    /* Returns the message type byte from a response frame. */
    return static_cast<protocol::MessageType>(frame[2]);
}

protocol::RejectionReason readReason(const protocol::Frame& frame) {
    /* Returns the reason code byte from a Rejected response frame. */
    return static_cast<protocol::RejectionReason>(frame[12]);
}

struct PipelineFixture {
    TempJournalPath temp;
    SymbolTable symbols;
    sequencer::Sequencer seq{1, []() { return 1000; }};
    matching_core::MatchingState state;
    journal::CommandJournal journal_file;
    ExchangePipeline pipeline;

    explicit PipelineFixture(const std::string& name)
        : temp(name),
          symbols(makeSymbols()),
          state(makeState()),
          journal_file(*journal::CommandJournal::open(temp.path(), {1})),
          pipeline(symbols, seq, journal_file, state) {}

    static SymbolTable makeSymbols() {
        SymbolTable table;
        table.registerSymbol(1, "AAPL");
        return table;
    }

    static matching_core::MatchingState makeState() {
        matching_core::MatchingState s;
        s.addSymbol(1);
        return s;
    }
};

constexpr protocol::TickerBytes aapl{'A', 'A', 'P', 'L'};
constexpr protocol::TickerBytes unknown_ticker{'Z', 'Z', 'Z', 'Z'};

TEST(SymbolTableTest, RegistersValidSymbolsAndRejectsConflicts) {
    SymbolTable table;
    EXPECT_FALSE(table.registerSymbol(0, "AAPL"));
    EXPECT_FALSE(table.registerSymbol(1, "aapl"));
    EXPECT_FALSE(table.registerSymbol(1, ""));
    EXPECT_FALSE(table.registerSymbol(1, "ABCDE"));
    EXPECT_TRUE(table.registerSymbol(1, "AAPL"));
    EXPECT_FALSE(table.registerSymbol(1, "MSFT"));
    EXPECT_FALSE(table.registerSymbol(2, "AAPL"));

    EXPECT_EQ(table.findSymbolId(aapl), 1);
    EXPECT_EQ(table.findTicker(1), aapl);
    EXPECT_FALSE(table.findSymbolId(unknown_ticker).has_value());
    EXPECT_FALSE(table.findTicker(99).has_value());
}

TEST(ExchangePipelineTest, MalformedFrameIsRejectedWithoutSequencingOrJournaling) {
    PipelineFixture fx{"malformed"};

    // Bad message type with decodable client_msg_seq = 77
    auto bad_type =
        makeAddOrderFrame(77, 1, protocol::WireSide::buy, aapl, 100, 5, 1);
    bad_type[2] = 99;
    const auto out = fx.pipeline.handleFrame(10, bad_type);

    ASSERT_EQ(out.session_messages.size(), 1);
    EXPECT_FALSE(out.close_connection);
    EXPECT_EQ(out.session_messages[0].session_id, 10);
    EXPECT_EQ(readType(out.session_messages[0].frame),
              protocol::MessageType::rejected);
    EXPECT_EQ(readU64(out.session_messages[0].frame, 4), 77);
    EXPECT_EQ(readReason(out.session_messages[0].frame),
              protocol::RejectionReason::malformed_request);
    EXPECT_EQ(fx.seq.getNextSequence(), 1);

    fx.journal_file.close();
    const auto replay = journal::CommandJournal::readAll(fx.temp.path());
    ASSERT_TRUE(replay.has_value());
    EXPECT_TRUE(replay->records.empty());
}

TEST(ExchangePipelineTest, UnrecoverableLengthClosesConnectionWithoutJournaling) {
    PipelineFixture fx{"unrecoverable"};
    const protocol::Frame bad_length{0x00, 0x05, 0x01, 0x01, 0x00};

    const auto out = fx.pipeline.handleFrame(10, bad_length);

    ASSERT_EQ(out.session_messages.size(), 1);
    EXPECT_TRUE(out.close_connection);
    EXPECT_EQ(readType(out.session_messages[0].frame),
              protocol::MessageType::rejected);
    EXPECT_EQ(readU64(out.session_messages[0].frame, 4), 0);
    EXPECT_EQ(readReason(out.session_messages[0].frame),
              protocol::RejectionReason::malformed_request);
    EXPECT_EQ(fx.seq.getNextSequence(), 1);
}

TEST(ExchangePipelineTest, CrossingAddOrderEmitsAcceptedAndTwoSidedTradeReports) {
    PipelineFixture fx{"crossing"};

    const auto sell_out = fx.pipeline.handleFrame(
        1, makeAddOrderFrame(10, 1, protocol::WireSide::sell, aapl, 100, 5, 1));
    ASSERT_EQ(sell_out.session_messages.size(), 1);
    EXPECT_TRUE(sell_out.trade_reports.empty());
    EXPECT_EQ(readType(sell_out.session_messages[0].frame),
              protocol::MessageType::accepted);
    EXPECT_EQ(readU64(sell_out.session_messages[0].frame, 4), 10);
    EXPECT_EQ(readU64(sell_out.session_messages[0].frame, 12), 1);

    const auto buy_out = fx.pipeline.handleFrame(
        2, makeAddOrderFrame(20, 2, protocol::WireSide::buy, aapl, 105, 3, 1));
    ASSERT_EQ(buy_out.session_messages.size(), 1);
    EXPECT_EQ(readType(buy_out.session_messages[0].frame),
              protocol::MessageType::accepted);
    EXPECT_EQ(readU64(buy_out.session_messages[0].frame, 12), 2);

    ASSERT_EQ(buy_out.trade_reports.size(), 2);
    const auto& buyer_report = buy_out.trade_reports[0];
    const auto& seller_report = buy_out.trade_reports[1];

    EXPECT_EQ(buyer_report.trader_id, 2);
    EXPECT_EQ(readType(buyer_report.frame), protocol::MessageType::trade_report);
    EXPECT_EQ(readU64(buyer_report.frame, 4), 20);  // triggering side echoes seq
    EXPECT_EQ(readU64(buyer_report.frame, 12), 2);  // buyer's order_id
    EXPECT_EQ(buyer_report.frame[20], static_cast<std::uint8_t>(protocol::WireSide::buy));
    EXPECT_EQ(readU64(buyer_report.frame, 25), 100);  // resting sell price
    EXPECT_EQ(readU64(buyer_report.frame, 33), 3);    // traded qty

    EXPECT_EQ(seller_report.trader_id, 1);
    EXPECT_EQ(readType(seller_report.frame), protocol::MessageType::trade_report);
    EXPECT_EQ(readU64(seller_report.frame, 4), 0);   // waiting side gets 0
    EXPECT_EQ(readU64(seller_report.frame, 12), 1);  // seller's order_id
    EXPECT_EQ(seller_report.frame[20], static_cast<std::uint8_t>(protocol::WireSide::sell));
    EXPECT_EQ(readU64(seller_report.frame, 25), 100);
    EXPECT_EQ(readU64(seller_report.frame, 33), 3);
}

TEST(ExchangePipelineTest, SemanticRejectsAreStampedJournaledAndReturned) {
    PipelineFixture fx{"semantic_reject"};

    const auto unknown_out = fx.pipeline.handleFrame(
        1, makeAddOrderFrame(5, 1, protocol::WireSide::buy, unknown_ticker, 100, 1, 1));
    EXPECT_EQ(readReason(unknown_out.session_messages[0].frame),
              protocol::RejectionReason::unknown_symbol);

    const auto bad_price = fx.pipeline.handleFrame(
        1, makeAddOrderFrame(6, 1, protocol::WireSide::buy, aapl, -1, 1, 2));
    EXPECT_EQ(readReason(bad_price.session_messages[0].frame),
              protocol::RejectionReason::invalid_price);

    ASSERT_EQ(readType(fx.pipeline.handleFrame(
                  1, makeAddOrderFrame(7, 1, protocol::WireSide::buy, aapl, 100, 5, 10))
                           .session_messages[0].frame),
              protocol::MessageType::accepted);
    const auto dup = fx.pipeline.handleFrame(
        1, makeAddOrderFrame(8, 1, protocol::WireSide::buy, aapl, 100, 5, 10));
    EXPECT_EQ(readReason(dup.session_messages[0].frame),
              protocol::RejectionReason::duplicate_order);

    const auto bad_symbol_modify = fx.pipeline.handleFrame(
        1, makeModifyOrderFrame(9, 1, 1, unknown_ticker, protocol::WireSide::buy, 100, 4));
    EXPECT_EQ(readReason(bad_symbol_modify.session_messages[0].frame),
              protocol::RejectionReason::cannot_change_symbol);

    EXPECT_EQ(fx.seq.getNextSequence(), 6);
    fx.journal_file.close();
    const auto replay = journal::CommandJournal::readAll(fx.temp.path());
    ASSERT_TRUE(replay.has_value());
    EXPECT_EQ(replay->records.size(), 5);
}

TEST(ExchangePipelineTest, JournalWriteFailureRejectsWithoutMutatingEngine) {
    PipelineFixture fx{"journal_fail"};
    fx.journal_file.close();

    const auto out = fx.pipeline.handleFrame(
        1, makeAddOrderFrame(1, 1, protocol::WireSide::buy, aapl, 100, 5, 1));

    ASSERT_EQ(out.session_messages.size(), 1);
    EXPECT_EQ(readType(out.session_messages[0].frame),
              protocol::MessageType::rejected);
    EXPECT_EQ(readReason(out.session_messages[0].frame),
              protocol::RejectionReason::journal_write_failed);
    EXPECT_FALSE(fx.state.bestOrder(1, matching_core::Side::buy).has_value());
}

TEST(ExchangePipelineTest, OwnershipUsesTraderIdAcrossDifferentSessions) {
    PipelineFixture fx{"ownership"};

    // Trader 1 places order on session 1
    const auto add_out = fx.pipeline.handleFrame(
        1, makeAddOrderFrame(1, 1, protocol::WireSide::buy, aapl, 100, 5, 42));
    ASSERT_EQ(readType(add_out.session_messages[0].frame),
              protocol::MessageType::accepted);

    // Trader 2 cannot cancel on session 2
    const auto wrong_owner = fx.pipeline.handleFrame(
        2, makeCancelOrderFrame(2, 2, 1));
    EXPECT_EQ(readReason(wrong_owner.session_messages[0].frame),
              protocol::RejectionReason::wrong_owner);

    // Trader 1 reconnects on a new session (3) and modifies then cancels
    const auto modify_out = fx.pipeline.handleFrame(
        3, makeModifyOrderFrame(3, 1, 1, aapl, protocol::WireSide::buy, 101, 4));
    EXPECT_EQ(readType(modify_out.session_messages[0].frame),
              protocol::MessageType::modified);
    EXPECT_EQ(fx.pipeline.handleFrame(3, makeCancelOrderFrame(4, 1, 1))
                  .session_messages[0]
                  .frame[2],
              static_cast<std::uint8_t>(protocol::MessageType::cancelled));
}

}  // namespace
}  // namespace stock_exchange::app

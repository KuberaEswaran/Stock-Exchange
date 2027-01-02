#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <stock_exchange/app/exchange_pipeline.hpp>
#include <stock_exchange/app/exchange_server.hpp>
#include <stock_exchange/app/symbol_table.hpp>
#include <stock_exchange/gateway/gateway.hpp>
#include <stock_exchange/journal/command_journal.hpp>
#include <stock_exchange/protocol/messages.hpp>
#include <stock_exchange/sequencer/sequencer.hpp>

namespace stock_exchange::app {
namespace {

constexpr protocol::TickerBytes aapl{'A', 'A', 'P', 'L'};
constexpr protocol::TickerBytes zzzz{'Z', 'Z', 'Z', 'Z'};

class TempJournalPath {
public:
    explicit TempJournalPath(const std::string& name)
        : path_(std::filesystem::temp_directory_path() /
                ("stock_exchange_server_test_" + name + "_" +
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
    /* Appends value in big-endian byte order for building test wire frames. */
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

class TestTcpClient {
public:
    explicit TestTcpClient(std::uint16_t port) {
        /* Connects a blocking loopback TCP socket with a finite receive timeout. */
        fd_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (fd_ < 0) {
            return;
        }
        timeval timeout{.tv_sec = 2, .tv_usec = 0};
        ::setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = htons(port);
        if (::connect(fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) !=
            0) {
            ::close(fd_);
            fd_ = -1;
        }
    }

    ~TestTcpClient() { close(); }
    TestTcpClient(const TestTcpClient&) = delete;
    TestTcpClient& operator=(const TestTcpClient&) = delete;

    bool isConnected() const { return fd_ >= 0; }

    bool sendFrame(const protocol::Frame& frame) {
        /* Sends all bytes of frame over the connected socket. */
        std::size_t sent_total = 0;
        while (sent_total < frame.size()) {
            const ssize_t sent = ::send(
                fd_, frame.data() + sent_total, frame.size() - sent_total,
                MSG_NOSIGNAL);
            if (sent <= 0) {
                return false;
            }
            sent_total += static_cast<std::size_t>(sent);
        }
        return true;
    }

    protocol::Frame receiveFrame() {
        /* Reads one complete length-prefixed frame from the server. */
        std::array<std::uint8_t, 2> header{};
        if (!readExact(header.data(), header.size())) {
            return {};
        }
        const std::size_t body_len =
            (static_cast<std::size_t>(header[0]) << 8U) |
            static_cast<std::size_t>(header[1]);
        protocol::Frame frame(2 + body_len);
        frame[0] = header[0];
        frame[1] = header[1];
        if (!readExact(frame.data() + 2, body_len)) {
            return {};
        }
        return frame;
    }

    void close() {
        /* Closes the client socket if still open. */
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
    }

private:
    bool readExact(std::uint8_t* dest, std::size_t count) {
        /* Reads exactly count bytes from fd_. */
        std::size_t total = 0;
        while (total < count) {
            const ssize_t n = ::recv(fd_, dest + total, count - total, 0);
            if (n <= 0) {
                return false;
            }
            total += static_cast<std::size_t>(n);
        }
        return true;
    }

    int fd_{-1};
};

class RunningServer {
public:
    explicit RunningServer(const std::string& name)
        : temp_(name),
          journal_(*journal::CommandJournal::open(temp_.path(), {1})) {
        /* Starts Gateway + ExchangeServer on a background thread using port 0. */
        symbols_.registerSymbol(1, "AAPL");
        state_.addSymbol(1);
        gateway_.start();
        port_ = *gateway_.listeningPort();
        pipeline_ = std::make_unique<ExchangePipeline>(
            symbols_, sequencer_, journal_, state_);
        server_ = std::make_unique<ExchangeServer>(gateway_, *pipeline_);
        thread_ = std::thread([this]() {
            while (running_.load()) {
                server_->runOnce(std::chrono::milliseconds{10});
            }
        });
    }

    ~RunningServer() { stop(); }

    std::uint16_t port() const { return port_; }
    const matching_core::MatchingState& state() const { return state_; }
    const std::filesystem::path& journalPath() const { return temp_.path(); }

    void stop() {
        /* Stops the server thread and closes the gateway and journal cleanly. */
        if (running_.exchange(false)) {
            if (thread_.joinable()) {
                thread_.join();
            }
            gateway_.close();
            journal_.close();
        }
    }

private:
    TempJournalPath temp_;
    SymbolTable symbols_;
    sequencer::Sequencer sequencer_{1, []() { return 1000; }};
    matching_core::MatchingState state_;
    journal::CommandJournal journal_;
    gateway::Gateway gateway_{gateway::GatewayConfig{.port = 0}};
    std::uint16_t port_{0};
    std::unique_ptr<ExchangePipeline> pipeline_;
    std::unique_ptr<ExchangeServer> server_;
    std::atomic<bool> running_{true};
    std::thread thread_;
};

TEST(ExchangeServerTest, AcceptedRejectedAndMalformedRoundTripOverTcp) {
    RunningServer server{"roundtrip"};
    TestTcpClient client{server.port()};
    ASSERT_TRUE(client.isConnected());

    // 1. Valid AddOrder -> Accepted with OrderId = 1
    ASSERT_TRUE(client.sendFrame(
        makeAddOrderFrame(10, 1, protocol::WireSide::buy, aapl, 100, 5, 1)));
    const auto accepted = client.receiveFrame();
    ASSERT_EQ(accepted.size(), 20);
    EXPECT_EQ(readType(accepted), protocol::MessageType::accepted);
    EXPECT_EQ(readU64(accepted, 4), 10);
    EXPECT_EQ(readU64(accepted, 12), 1);

    // 2. Semantic reject (unknown ticker) -> correlated Rejected
    ASSERT_TRUE(client.sendFrame(
        makeAddOrderFrame(11, 1, protocol::WireSide::buy, zzzz, 100, 5, 2)));
    const auto rejected = client.receiveFrame();
    ASSERT_EQ(rejected.size(), 13);
    EXPECT_EQ(readType(rejected), protocol::MessageType::rejected);
    EXPECT_EQ(readU64(rejected, 4), 11);
    EXPECT_EQ(static_cast<protocol::RejectionReason>(rejected[12]),
              protocol::RejectionReason::unknown_symbol);

    // 3. Recoverable malformed frame -> Rejected(MalformedRequest), stays connected
    auto bad_type =
        makeAddOrderFrame(12, 1, protocol::WireSide::buy, aapl, 100, 5, 3);
    bad_type[2] = 99;
    ASSERT_TRUE(client.sendFrame(bad_type));
    const auto malformed = client.receiveFrame();
    ASSERT_EQ(malformed.size(), 13);
    EXPECT_EQ(readU64(malformed, 4), 12);
    EXPECT_EQ(static_cast<protocol::RejectionReason>(malformed[12]),
              protocol::RejectionReason::malformed_request);

    // 4. Connection is still usable after recoverable malformed frame
    ASSERT_TRUE(client.sendFrame(makeCancelOrderFrame(13, 1, 1)));
    const auto cancelled = client.receiveFrame();
    ASSERT_EQ(cancelled.size(), 40);
    EXPECT_EQ(readType(cancelled), protocol::MessageType::cancelled);

    // 5. Unrecoverable length (5 < 10-byte message header; total frame = 7 bytes)
    ASSERT_TRUE(client.sendFrame(
        protocol::Frame{0x00, 0x05, 0x01, 0x01, 0x00, 0x00, 0x00}));
    const auto fatal = client.receiveFrame();
    ASSERT_EQ(fatal.size(), 13);
    EXPECT_EQ(readU64(fatal, 4), 0);
    EXPECT_EQ(static_cast<protocol::RejectionReason>(fatal[12]),
              protocol::RejectionReason::malformed_request);
    EXPECT_TRUE(client.receiveFrame().empty());
}

TEST(ExchangeServerTest, TwoSidedTradeReportsDeliverToBothConnectedTraders) {
    RunningServer server{"two_sided"};
    TestTcpClient seller{server.port()};
    TestTcpClient buyer{server.port()};
    ASSERT_TRUE(seller.isConnected());
    ASSERT_TRUE(buyer.isConnected());

    ASSERT_TRUE(seller.sendFrame(
        makeAddOrderFrame(1, 1, protocol::WireSide::sell, aapl, 100, 5, 1)));
    const auto sell_ack = seller.receiveFrame();
    ASSERT_EQ(readType(sell_ack), protocol::MessageType::accepted);

    ASSERT_TRUE(buyer.sendFrame(
        makeAddOrderFrame(2, 2, protocol::WireSide::buy, aapl, 105, 3, 1)));
    const auto buy_ack = buyer.receiveFrame();
    ASSERT_EQ(readType(buy_ack), protocol::MessageType::accepted);

    const auto buyer_trade = buyer.receiveFrame();
    ASSERT_EQ(buyer_trade.size(), 49);
    EXPECT_EQ(readType(buyer_trade), protocol::MessageType::trade_report);
    EXPECT_EQ(readU64(buyer_trade, 4), 2);
    EXPECT_EQ(readU64(buyer_trade, 12), 2);
    EXPECT_EQ(readU64(buyer_trade, 25), 100);
    EXPECT_EQ(readU64(buyer_trade, 33), 3);

    const auto seller_trade = seller.receiveFrame();
    ASSERT_EQ(seller_trade.size(), 49);
    EXPECT_EQ(readType(seller_trade), protocol::MessageType::trade_report);
    EXPECT_EQ(readU64(seller_trade, 4), 0);
    EXPECT_EQ(readU64(seller_trade, 12), 1);
    EXPECT_EQ(readU64(seller_trade, 25), 100);
    EXPECT_EQ(readU64(seller_trade, 33), 3);
}

TEST(ExchangeServerTest, DisconnectDoesNotCancelAndReconnectPreservesOwnership) {
    RunningServer server{"reconnect"};

    // Trader 1 rests a sell order then disconnects
    {
        TestTcpClient trader1{server.port()};
        ASSERT_TRUE(trader1.isConnected());
        ASSERT_TRUE(trader1.sendFrame(
            makeAddOrderFrame(1, 1, protocol::WireSide::sell, aapl, 100, 6, 1)));
        ASSERT_EQ(readType(trader1.receiveFrame()),
                  protocol::MessageType::accepted);
    }

    // Trader 2 partially fills trader 1's order while trader 1 is offline.
    // Trade is still recorded; delivery to disconnected trader 1 is skipped.
    TestTcpClient trader2{server.port()};
    ASSERT_TRUE(trader2.isConnected());
    ASSERT_TRUE(trader2.sendFrame(
        makeAddOrderFrame(2, 2, protocol::WireSide::buy, aapl, 100, 2, 1)));
    ASSERT_EQ(readType(trader2.receiveFrame()),
              protocol::MessageType::accepted);
    const auto trader2_trade = trader2.receiveFrame();
    ASSERT_EQ(readType(trader2_trade), protocol::MessageType::trade_report);
    EXPECT_EQ(readU64(trader2_trade, 33), 2);

    // Trader 1 reconnects on a new SessionId and cancels the remaining 4 shares
    TestTcpClient trader1_reconnected{server.port()};
    ASSERT_TRUE(trader1_reconnected.isConnected());
    ASSERT_TRUE(trader1_reconnected.sendFrame(
        makeCancelOrderFrame(3, 1, 1)));
    const auto cancelled = trader1_reconnected.receiveFrame();
    ASSERT_EQ(cancelled.size(), 40);
    EXPECT_EQ(readType(cancelled), protocol::MessageType::cancelled);
    EXPECT_EQ(readU64(cancelled, 32), 4);
}

TEST(ExchangeServerTest, ManyConcurrentTradersRunCleanlyWithoutRaces) {
    RunningServer server{"concurrent"};
    constexpr int trader_count = 6;
    constexpr int orders_per_trader = 20;

    std::vector<std::thread> clients;
    clients.reserve(trader_count);
    std::atomic<int> accepted_count{0};

    for (int t = 0; t < trader_count; ++t) {
        clients.emplace_back([&, t]() {
            TestTcpClient client{server.port()};
            ASSERT_TRUE(client.isConnected());
            const auto trader_id = static_cast<std::uint64_t>(t + 1);
            const auto side =
                t % 2 == 0 ? protocol::WireSide::buy : protocol::WireSide::sell;
            for (int i = 0; i < orders_per_trader; ++i) {
                ASSERT_TRUE(client.sendFrame(makeAddOrderFrame(
                    static_cast<std::uint64_t>(i + 1), trader_id, side, aapl,
                    100, 1, static_cast<std::uint64_t>(i + 1))));
                // Drain until we see the Accepted response (skipping interleaved TradeReports)
                while (true) {
                    const auto frame = client.receiveFrame();
                    ASSERT_FALSE(frame.empty());
                    if (readType(frame) == protocol::MessageType::accepted) {
                        accepted_count.fetch_add(1);
                        break;
                    }
                    ASSERT_EQ(readType(frame),
                              protocol::MessageType::trade_report);
                }
            }
        });
    }

    for (auto& thread : clients) {
        thread.join();
    }
    EXPECT_EQ(accepted_count.load(), trader_count * orders_per_trader);

    server.stop();
    const auto replay = journal::CommandJournal::readAll(server.journalPath());
    ASSERT_TRUE(replay.has_value());
    EXPECT_EQ(replay->records.size(),
              static_cast<std::size_t>(trader_count * orders_per_trader));
}

}  // namespace
}  // namespace stock_exchange::app

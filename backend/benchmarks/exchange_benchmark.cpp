#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string_view>
#include <vector>

#include <unistd.h>

#include <stock_exchange/app/exchange_pipeline.hpp>
#include <stock_exchange/app/symbol_table.hpp>
#include <stock_exchange/journal/command_journal.hpp>
#include <stock_exchange/matching_core/matching_engine.hpp>
#include <stock_exchange/protocol/messages.hpp>
#include <stock_exchange/sequencer/sequencer.hpp>

namespace {

using Clock = std::chrono::steady_clock;

constexpr std::size_t warmup_orders = 10'000;
constexpr std::size_t measured_orders = 100'000;
constexpr std::size_t fsync_orders = 1'000;
constexpr stock_exchange::protocol::TickerBytes aapl{'A', 'A', 'P', 'L'};

struct Stats {
    std::string_view label;
    std::string_view durability;
    std::size_t orders{};
    double orders_per_sec{};
    std::int64_t p50_ns{};
    std::int64_t p99_ns{};
    std::int64_t p999_ns{};
    std::int64_t max_ns{};
};

void appendBigEndian(stock_exchange::protocol::Frame& out,
                     std::uint64_t value,
                     std::size_t byte_count) {
    /* Appends value in big-endian byte order for building benchmark frames. */
    for (std::size_t index = 0; index < byte_count; ++index) {
        out.push_back(static_cast<std::uint8_t>(
            value >> ((byte_count - index - 1) * 8U)));
    }
}

stock_exchange::protocol::Frame makeAddOrderFrame(
    std::uint64_t seq,
    std::uint64_t trader_id,
    stock_exchange::protocol::WireSide side,
    std::int64_t price,
    std::uint64_t quantity,
    std::uint64_t client_order_id) {
    /* Builds one 49-byte revised v1 AddOrder wire frame. */
    stock_exchange::protocol::Frame frame;
    frame.reserve(49);
    appendBigEndian(frame, 47, 2);
    appendBigEndian(frame, 1, 1);
    appendBigEndian(frame, 1, 1);
    appendBigEndian(frame, seq, 8);
    appendBigEndian(frame, trader_id, 8);
    appendBigEndian(frame, static_cast<std::uint8_t>(side), 1);
    frame.insert(frame.end(), aapl.begin(), aapl.end());
    appendBigEndian(frame, static_cast<std::uint64_t>(price), 8);
    appendBigEndian(frame, quantity, 8);
    appendBigEndian(frame, client_order_id, 8);
    return frame;
}

std::int64_t percentileNs(const std::vector<std::int64_t>& sorted_ns,
                          double quantile) {
    /* Returns the nearest-rank latency percentile in nanoseconds. */
    if (sorted_ns.empty()) {
        return 0;
    }
    const auto index = static_cast<std::size_t>(
        quantile * static_cast<double>(sorted_ns.size() - 1));
    return sorted_ns[index];
}

Stats summarize(std::string_view label,
                std::string_view durability,
                std::vector<std::int64_t>& latencies_ns,
                double total_seconds) {
    /* Sorts per-order latencies and computes throughput and tail percentiles. */
    std::sort(latencies_ns.begin(), latencies_ns.end());
    return Stats{
        .label = label,
        .durability = durability,
        .orders = latencies_ns.size(),
        .orders_per_sec =
            static_cast<double>(latencies_ns.size()) / total_seconds,
        .p50_ns = percentileNs(latencies_ns, 0.50),
        .p99_ns = percentileNs(latencies_ns, 0.99),
        .p999_ns = percentileNs(latencies_ns, 0.999),
        .max_ns = latencies_ns.empty() ? 0 : latencies_ns.back(),
    };
}

void printStats(const Stats& stats) {
    /* Prints one benchmark summary line with throughput and latency quantiles. */
    std::cout << stats.label << " [" << stats.durability << "] "
              << "orders=" << stats.orders
              << " throughput=" << static_cast<std::uint64_t>(stats.orders_per_sec)
              << " orders/s"
              << " p50=" << stats.p50_ns << "ns"
              << " p99=" << stats.p99_ns << "ns"
              << " p99.9=" << stats.p999_ns << "ns"
              << " max=" << stats.max_ns << "ns\n";
}

Stats benchmarkEngineOnly() {
    /* Measures in-memory MatchingEngine::addOrder throughput and latency. */
    stock_exchange::matching_core::MatchingState state;
    state.addSymbol(1);

    for (std::size_t i = 0; i < warmup_orders; ++i) {
        const auto side = i % 2 == 0 ? stock_exchange::matching_core::Side::buy
                                     : stock_exchange::matching_core::Side::sell;
        const auto price = static_cast<stock_exchange::matching_core::PriceTicks>(
            98 + (i % 5));
        stock_exchange::matching_core::MatchingEngine::addOrder(
            state,
            {.trader_id = (i % 10) + 1,
             .client_order_id = i + 1,
             .symbol = 1,
             .side = side,
             .type = stock_exchange::matching_core::OrderType::limit,
             .price = price,
             .quantity = 5},
            i + 1, i + 1);
    }

    std::vector<std::int64_t> latencies_ns;
    latencies_ns.reserve(measured_orders);
    const auto run_start = Clock::now();
    for (std::size_t i = 0; i < measured_orders; ++i) {
        const std::size_t id = warmup_orders + i + 1;
        const auto side = i % 2 == 0 ? stock_exchange::matching_core::Side::buy
                                     : stock_exchange::matching_core::Side::sell;
        const auto price = static_cast<stock_exchange::matching_core::PriceTicks>(
            98 + (i % 5));
        const auto start = Clock::now();
        stock_exchange::matching_core::MatchingEngine::addOrder(
            state,
            {.trader_id = (i % 10) + 1,
             .client_order_id = id,
             .symbol = 1,
             .side = side,
             .type = stock_exchange::matching_core::OrderType::limit,
             .price = price,
             .quantity = 5},
            id, id);
        const auto end = Clock::now();
        latencies_ns.push_back(
            std::chrono::duration_cast<std::chrono::nanoseconds>(end - start)
                .count());
    }
    const double total_seconds =
        std::chrono::duration<double>(Clock::now() - run_start).count();
    return summarize("engine_only", "none (RAM)", latencies_ns, total_seconds);
}

Stats benchmarkPipelineWriteOnly() {
    /* Measures full ExchangePipeline (decode -> stamp -> write() -> match -> encode). */
    const auto journal_path =
        std::filesystem::temp_directory_path() /
        ("stock_exchange_bench_pipeline_" + std::to_string(::getpid()) +
         ".sejl");
    std::filesystem::remove(journal_path);

    stock_exchange::app::SymbolTable symbols;
    symbols.registerSymbol(1, "AAPL");
    stock_exchange::matching_core::MatchingState state;
    state.addSymbol(1);
    stock_exchange::sequencer::Sequencer seq{1};
    auto journal = stock_exchange::journal::CommandJournal::open(
        journal_path, symbols.symbolIds());
    stock_exchange::app::ExchangePipeline pipeline{
        symbols, seq, *journal, state};

    for (std::size_t i = 0; i < warmup_orders; ++i) {
        const auto side = i % 2 == 0
                              ? stock_exchange::protocol::WireSide::buy
                              : stock_exchange::protocol::WireSide::sell;
        const auto frame = makeAddOrderFrame(
            i + 1, (i % 10) + 1, side, 98 + static_cast<std::int64_t>(i % 5), 5,
            i + 1);
        pipeline.handleFrame(1, frame);
    }

    // Pre-build frames so frame construction is excluded from pipeline timing.
    std::vector<stock_exchange::protocol::Frame> frames;
    frames.reserve(measured_orders);
    for (std::size_t i = 0; i < measured_orders; ++i) {
        const std::size_t id = warmup_orders + i + 1;
        const auto side = i % 2 == 0
                              ? stock_exchange::protocol::WireSide::buy
                              : stock_exchange::protocol::WireSide::sell;
        frames.push_back(makeAddOrderFrame(
            id, (i % 10) + 1, side, 98 + static_cast<std::int64_t>(i % 5), 5,
            id));
    }

    std::vector<std::int64_t> latencies_ns;
    latencies_ns.reserve(measured_orders);
    const auto run_start = Clock::now();
    for (const auto& frame : frames) {
        const auto start = Clock::now();
        (void)pipeline.handleFrame(1, frame);
        const auto end = Clock::now();
        latencies_ns.push_back(
            std::chrono::duration_cast<std::chrono::nanoseconds>(end - start)
                .count());
    }
    const double total_seconds =
        std::chrono::duration<double>(Clock::now() - run_start).count();

    journal->close();
    std::filesystem::remove(journal_path);
    return summarize("full_pipeline", "write() no fsync", latencies_ns,
                     total_seconds);
}

Stats benchmarkJournalFsync() {
    /* Measures journal append() + fsync() cost separately on a smaller run. */
    const auto journal_path =
        std::filesystem::temp_directory_path() /
        ("stock_exchange_bench_fsync_" + std::to_string(::getpid()) + ".sejl");
    std::filesystem::remove(journal_path);

    auto journal =
        stock_exchange::journal::CommandJournal::open(journal_path, {1});

    std::vector<std::int64_t> latencies_ns;
    latencies_ns.reserve(fsync_orders);
    const auto run_start = Clock::now();
    for (std::size_t i = 0; i < fsync_orders; ++i) {
        const stock_exchange::journal::JournalRecord record{
            .sequence = i + 1,
            .timestamp = i + 1,
            .command = stock_exchange::matching_core::AddOrderCommand{
                .trader_id = 1,
                .client_order_id = i + 1,
                .symbol = 1,
                .side = stock_exchange::matching_core::Side::buy,
                .type = stock_exchange::matching_core::OrderType::limit,
                .price = 100,
                .quantity = 5,
            },
        };
        const auto start = Clock::now();
        (void)journal->append(record);
        (void)journal->sync();
        const auto end = Clock::now();
        latencies_ns.push_back(
            std::chrono::duration_cast<std::chrono::nanoseconds>(end - start)
                .count());
    }
    const double total_seconds =
        std::chrono::duration<double>(Clock::now() - run_start).count();

    journal->close();
    std::filesystem::remove(journal_path);
    return summarize("journal_only", "write() + fsync()", latencies_ns,
                     total_seconds);
}

}  // namespace

int main() {
    /* Runs Release-build matching, full-pipeline, and fsync benchmarks. */
    printStats(benchmarkEngineOnly());
    printStats(benchmarkPipelineWriteOnly());
    printStats(benchmarkJournalFsync());
    return 0;
}

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <iostream>

#include <stock_exchange/app/exchange_pipeline.hpp>
#include <stock_exchange/app/exchange_server.hpp>
#include <stock_exchange/app/symbol_table.hpp>
#include <stock_exchange/gateway/gateway.hpp>
#include <stock_exchange/journal/journal_recovery.hpp>
#include <stock_exchange/matching_core/matching_engine.hpp>
#include <stock_exchange/sequencer/sequencer.hpp>

namespace {

std::atomic<bool> keep_running{true};

void handleShutdownSignal(int) {
    /* Flags the main event loop to stop cleanly on SIGINT or SIGTERM. */
    keep_running.store(false);
}

stock_exchange::app::SymbolTable buildDefaultSymbols() {
    /* Registers the default development symbol table. */
    stock_exchange::app::SymbolTable table;
    table.registerSymbol(1, "AAPL");
    table.registerSymbol(2, "MSFT");
    table.registerSymbol(3, "GOOG");
    return table;
}

}  // namespace

int main() {
    /* Recovers journal state, starts the TCP gateway, and runs the exchange loop. */
    std::signal(SIGINT, handleShutdownSignal);
    std::signal(SIGTERM, handleShutdownSignal);

    // 1. Register symbols and recover journal + matching state
    const stock_exchange::app::SymbolTable symbol_table = buildDefaultSymbols();
    stock_exchange::matching_core::MatchingState matching_state;
    auto recovered = stock_exchange::journal::recoverJournalAndState(
        "exchange.sejl", symbol_table.symbolIds(), matching_state);
    if (!recovered.has_value()) {
        std::cerr << "Recovery failed (" << recovered.error().operation
                  << "): " << recovered.error().message << '\n';
        return EXIT_FAILURE;
    }

    // 2. Wire sequencer, pipeline, gateway, and server coordinator
    stock_exchange::sequencer::Sequencer sequencer{recovered->next_sequence};
    stock_exchange::app::ExchangePipeline pipeline{
        symbol_table, sequencer, recovered->journal, matching_state};
    stock_exchange::gateway::Gateway gateway;
    if (const auto started = gateway.start(); !started.has_value()) {
        std::cerr << "Gateway start failed (" << started.error().operation
                  << "): " << started.error().message << '\n';
        return EXIT_FAILURE;
    }
    stock_exchange::app::ExchangeServer server{gateway, pipeline};

    // 3. Process events until SIGINT or SIGTERM
    while (keep_running.load()) {
        const auto result = server.runOnce(std::chrono::milliseconds{100});
        if (!result.has_value()) {
            std::cerr << "Gateway error (" << result.error().operation
                      << "): " << result.error().message << '\n';
            return EXIT_FAILURE;
        }
    }

    gateway.close();
    recovered->journal.close();
    return EXIT_SUCCESS;
}

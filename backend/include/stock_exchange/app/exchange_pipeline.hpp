#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <stock_exchange/app/symbol_table.hpp>
#include <stock_exchange/journal/command_journal.hpp>
#include <stock_exchange/matching_core/matching_engine.hpp>
#include <stock_exchange/protocol/messages.hpp>
#include <stock_exchange/sequencer/sequencer.hpp>

namespace stock_exchange::app {

// Response routed back to the originating TCP session (routing metadata only).
struct SessionMessage {
    std::uint64_t session_id{};
    protocol::Frame frame;
};

// Trade alert addressed by TraderId so Task 23 delivers it to connected sessions.
struct TraderMessage {
    matching_core::TraderId trader_id{};
    protocol::Frame frame;
};

struct PipelineOutput {
    std::optional<matching_core::TraderId> triggering_trader_id;
    std::vector<SessionMessage> session_messages;
    std::vector<TraderMessage> trade_reports;
    bool close_connection{false};
};

// Coordinates one inbound frame end-to-end without performing socket I/O.
//
// Request flow:
//   decodeRequest() -> [malformed: reject, never sequence/journal]
//                   -> map to engine command
//                   -> Sequencer::nextStamp()
//                   -> CommandJournal::append() -> [error: reject, never mutate engine]
//                   -> MatchingEngine -> encode responses + two-sided TradeReports
class ExchangePipeline {
public:
    ExchangePipeline(const SymbolTable& symbol_table,
                     sequencer::Sequencer& sequencer,
                     journal::CommandJournal& journal,
                     matching_core::MatchingState& matching_state);

    // --- Request flow ---

    PipelineOutput handleFrame(std::uint64_t session_id,
                               std::span<const std::uint8_t> raw_frame);

private:
    const SymbolTable& symbol_table_;
    sequencer::Sequencer& sequencer_;
    journal::CommandJournal& journal_;
    matching_core::MatchingState& matching_state_;
};

}  // namespace stock_exchange::app

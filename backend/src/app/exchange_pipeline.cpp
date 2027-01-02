#include <stock_exchange/app/exchange_pipeline.hpp>

#include <utility>
#include <variant>

#include <stock_exchange/protocol/frame_decoder.hpp>
#include <stock_exchange/protocol/frame_encoder.hpp>

namespace stock_exchange::app {
namespace {

constexpr matching_core::SymbolId unknown_symbol_id = 0;

template <typename... Handlers>
struct Overloaded : Handlers... {
    using Handlers::operator()...;
};

// --- Error mapping helpers ---

protocol::RejectionReason mapAddError(matching_core::AddOrderError error) {
    /* Maps an AddOrderError to the corresponding wire RejectionReason code. */
    switch (error) {
        case matching_core::AddOrderError::unknown_symbol:
            return protocol::RejectionReason::unknown_symbol;
        case matching_core::AddOrderError::unsupported_order_type:
            return protocol::RejectionReason::unsupported_order_type;
        case matching_core::AddOrderError::invalid_price:
            return protocol::RejectionReason::invalid_price;
        case matching_core::AddOrderError::invalid_quantity:
            return protocol::RejectionReason::invalid_quantity;
        case matching_core::AddOrderError::duplicate_client_order_id:
            return protocol::RejectionReason::duplicate_order;
        case matching_core::AddOrderError::order_id_exhausted:
            return protocol::RejectionReason::order_id_exhausted;
        case matching_core::AddOrderError::order_id_collision:
            return protocol::RejectionReason::order_id_collision;
    }
    return protocol::RejectionReason::malformed_request;
}

protocol::RejectionReason mapCancelError(
    matching_core::CancelOrderError error) {
    /* Maps a CancelOrderError to the corresponding wire RejectionReason code. */
    switch (error) {
        case matching_core::CancelOrderError::order_not_found:
            return protocol::RejectionReason::order_not_found;
        case matching_core::CancelOrderError::wrong_owner:
            return protocol::RejectionReason::wrong_owner;
        case matching_core::CancelOrderError::order_not_open:
            return protocol::RejectionReason::order_not_open;
    }
    return protocol::RejectionReason::malformed_request;
}

protocol::RejectionReason mapModifyError(
    matching_core::ModifyOrderError error) {
    /* Maps a ModifyOrderError to the corresponding wire RejectionReason code. */
    switch (error) {
        case matching_core::ModifyOrderError::order_not_found:
            return protocol::RejectionReason::order_not_found;
        case matching_core::ModifyOrderError::wrong_owner:
            return protocol::RejectionReason::wrong_owner;
        case matching_core::ModifyOrderError::order_not_open:
            return protocol::RejectionReason::order_not_open;
        case matching_core::ModifyOrderError::cannot_change_symbol:
            return protocol::RejectionReason::cannot_change_symbol;
        case matching_core::ModifyOrderError::cannot_change_side:
            return protocol::RejectionReason::cannot_change_side;
        case matching_core::ModifyOrderError::invalid_price:
            return protocol::RejectionReason::invalid_price;
        case matching_core::ModifyOrderError::invalid_quantity:
            return protocol::RejectionReason::invalid_quantity;
        case matching_core::ModifyOrderError::order_id_collision:
            return protocol::RejectionReason::order_id_collision;
    }
    return protocol::RejectionReason::malformed_request;
}

// --- Wire <-> domain mapping helpers ---

matching_core::Side toDomainSide(protocol::WireSide side) {
    /* Converts a wire side enum to matching_core::Side. */
    return side == protocol::WireSide::buy ? matching_core::Side::buy
                                           : matching_core::Side::sell;
}

struct MappedRequest {
    std::uint64_t client_msg_seq{};
    matching_core::TraderId triggering_trader_id{};
    journal::JournalCommand command{};
};

MappedRequest mapWireRequest(const protocol::WireRequest& request,
                             const SymbolTable& symbol_table) {
    /* Converts a validated wire request into a matching-core command.
     * Unregistered tickers map to reserved SymbolId 0 for semantic rejection. */
    return std::visit(
        Overloaded{
            [&symbol_table](const protocol::WireAddOrderRequest& add) {
                const auto symbol = symbol_table.findSymbolId(add.ticker)
                                        .value_or(unknown_symbol_id);
                return MappedRequest{
                    .client_msg_seq = add.client_msg_seq,
                    .triggering_trader_id = add.trader_id,
                    .command = matching_core::AddOrderCommand{
                        .trader_id = add.trader_id,
                        .client_order_id = add.client_order_id,
                        .symbol = symbol,
                        .side = toDomainSide(add.side),
                        .type = matching_core::OrderType::limit,
                        .price = add.price_ticks,
                        .quantity = add.quantity,
                    },
                };
            },
            [](const protocol::WireCancelOrderRequest& cancel) {
                return MappedRequest{
                    .client_msg_seq = cancel.client_msg_seq,
                    .triggering_trader_id = cancel.trader_id,
                    .command = matching_core::CancelOrderCommand{
                        .trader_id = cancel.trader_id,
                        .order_id = cancel.order_id,
                    },
                };
            },
            [&symbol_table](const protocol::WireModifyOrderRequest& modify) {
                const auto symbol = symbol_table.findSymbolId(modify.ticker)
                                        .value_or(unknown_symbol_id);
                return MappedRequest{
                    .client_msg_seq = modify.client_msg_seq,
                    .triggering_trader_id = modify.trader_id,
                    .command = matching_core::ModifyOrderCommand{
                        .trader_id = modify.trader_id,
                        .order_id = modify.order_id,
                        .symbol = symbol,
                        .side = toDomainSide(modify.side),
                        .new_price = modify.new_price_ticks,
                        .new_total_quantity = modify.new_total_quantity,
                    },
                };
            },
        },
        request);
}

// --- Response encoding helpers ---

PipelineOutput makeRejectedOutput(std::uint64_t session_id,
                                  std::uint64_t ref_msg_seq,
                                  protocol::RejectionReason reason,
                                  bool close_connection = false) {
    /* Builds a PipelineOutput containing one Rejected response frame. */
    PipelineOutput output;
    output.close_connection = close_connection;
    output.session_messages.push_back(SessionMessage{
        .session_id = session_id,
        .frame = protocol::encodeRejected(protocol::RejectedResponse{
            .ref_msg_seq = ref_msg_seq,
            .reason = reason,
        }),
    });
    return output;
}

void appendTradeReports(const std::vector<matching_core::TradeEvent>& trades,
                        const SymbolTable& symbol_table,
                        std::uint64_t client_msg_seq,
                        matching_core::TraderId triggering_trader_id,
                        std::vector<TraderMessage>& out) {
    /* Encodes buyer and seller TradeReports separately without counterparty IDs.
     * Echoes client_msg_seq only to the triggering trader; waiting side gets 0. */
    for (const matching_core::TradeEvent& trade : trades) {
        const protocol::TickerBytes ticker =
            symbol_table.findTicker(trade.symbol).value_or(protocol::TickerBytes{});
        const bool buyer_triggered =
            trade.buyer_trader_id == triggering_trader_id;

        out.push_back(TraderMessage{
            .trader_id = trade.buyer_trader_id,
            .frame = protocol::encodeTradeReport(protocol::TradeReportResponse{
                .ref_msg_seq = buyer_triggered ? client_msg_seq : 0,
                .order_id = trade.buyer_order_id,
                .side = protocol::WireSide::buy,
                .ticker = ticker,
                .price_ticks = trade.price,
                .quantity = trade.quantity,
                .sequence = trade.sequence,
            }),
        });

        out.push_back(TraderMessage{
            .trader_id = trade.seller_trader_id,
            .frame = protocol::encodeTradeReport(protocol::TradeReportResponse{
                .ref_msg_seq = buyer_triggered ? 0 : client_msg_seq,
                .order_id = trade.seller_order_id,
                .side = protocol::WireSide::sell,
                .ticker = ticker,
                .price_ticks = trade.price,
                .quantity = trade.quantity,
                .sequence = trade.sequence,
            }),
        });
    }
}

PipelineOutput executeAndEncode(std::uint64_t session_id,
                                const MappedRequest& mapped,
                                const sequencer::CommandStamp& stamp,
                                const SymbolTable& symbol_table,
                                matching_core::MatchingState& matching_state) {
    /* Runs the journaled command through MatchingEngine and encodes wire outputs. */
    PipelineOutput output;

    std::visit(
        Overloaded{
            [&](const matching_core::AddOrderCommand& command) {
                const auto result = matching_core::MatchingEngine::addOrder(
                    matching_state, command, stamp.sequence, stamp.timestamp);
                const protocol::Frame response_frame = std::visit(
                    Overloaded{
                        [&](const matching_core::AcceptedEvent& accepted) {
                            return protocol::encodeAccepted(
                                protocol::AcceptedResponse{
                                    .ref_msg_seq = mapped.client_msg_seq,
                                    .order_id = accepted.order_id,
                                });
                        },
                        [&](const matching_core::RejectedEvent& rejected) {
                            return protocol::encodeRejected(
                                protocol::RejectedResponse{
                                    .ref_msg_seq = mapped.client_msg_seq,
                                    .reason = mapAddError(rejected.reason),
                                });
                        },
                    },
                    result.outcome);
                output.session_messages.push_back(SessionMessage{
                    .session_id = session_id,
                    .frame = response_frame,
                });
                appendTradeReports(result.trades, symbol_table,
                                   mapped.client_msg_seq,
                                   mapped.triggering_trader_id,
                                   output.trade_reports);
            },
            [&](const matching_core::CancelOrderCommand& command) {
                const auto result = matching_core::MatchingEngine::cancelOrder(
                    matching_state, command, stamp.sequence, stamp.timestamp);
                const protocol::Frame response_frame = std::visit(
                    Overloaded{
                        [&](const matching_core::CancelledEvent& cancelled) {
                            const auto ticker =
                                symbol_table.findTicker(cancelled.symbol)
                                    .value_or(protocol::TickerBytes{});
                            return protocol::encodeCancelled(
                                protocol::CancelledResponse{
                                    .ref_msg_seq = mapped.client_msg_seq,
                                    .order_id = cancelled.order_id,
                                    .client_order_id = cancelled.client_order_id,
                                    .ticker = ticker,
                                    .cancelled_quantity =
                                        cancelled.cancelled_quantity,
                                });
                        },
                        [&](const matching_core::CancelRejectedEvent& rejected) {
                            return protocol::encodeRejected(
                                protocol::RejectedResponse{
                                    .ref_msg_seq = mapped.client_msg_seq,
                                    .reason = mapCancelError(rejected.reason),
                                });
                        },
                    },
                    result.outcome);
                output.session_messages.push_back(SessionMessage{
                    .session_id = session_id,
                    .frame = response_frame,
                });
            },
            [&](const matching_core::ModifyOrderCommand& command) {
                const auto result = matching_core::MatchingEngine::modifyOrder(
                    matching_state, command, stamp.sequence, stamp.timestamp);
                const protocol::Frame response_frame = std::visit(
                    Overloaded{
                        [&](const matching_core::ModifiedEvent& modified) {
                            const auto ticker =
                                symbol_table.findTicker(modified.symbol)
                                    .value_or(protocol::TickerBytes{});
                            return protocol::encodeModified(
                                protocol::ModifiedResponse{
                                    .ref_msg_seq = mapped.client_msg_seq,
                                    .order_id = modified.order_id,
                                    .client_order_id = modified.client_order_id,
                                    .ticker = ticker,
                                    .new_price_ticks = modified.new_price,
                                    .new_total_quantity =
                                        modified.new_total_quantity,
                                    .open_quantity = modified.open_quantity,
                                });
                        },
                        [&](const matching_core::ModifyRejectedEvent& rejected) {
                            return protocol::encodeRejected(
                                protocol::RejectedResponse{
                                    .ref_msg_seq = mapped.client_msg_seq,
                                    .reason = mapModifyError(rejected.reason),
                                });
                        },
                    },
                    result.outcome);
                output.session_messages.push_back(SessionMessage{
                    .session_id = session_id,
                    .frame = response_frame,
                });
                appendTradeReports(result.trades, symbol_table,
                                   mapped.client_msg_seq,
                                   mapped.triggering_trader_id,
                                   output.trade_reports);
            },
        },
        mapped.command);

    return output;
}

}  // namespace

ExchangePipeline::ExchangePipeline(const SymbolTable& symbol_table,
                                   sequencer::Sequencer& sequencer,
                                   journal::CommandJournal& journal,
                                   matching_core::MatchingState& matching_state)
    : symbol_table_(symbol_table),
      sequencer_(sequencer),
      journal_(journal),
      matching_state_(matching_state) {
    /* Stores references to pipeline collaborators without taking ownership. */
}

// --- Request flow ---

PipelineOutput ExchangePipeline::handleFrame(
    std::uint64_t session_id, std::span<const std::uint8_t> raw_frame) {
    /* Decodes, stamps, journals, executes, and encodes responses for one frame.
     * Malformed frames stop before sequencing; journal failures stop before matching. */

    // 1. Validate frame syntax (never sequence or journal malformed input)
    const auto request = protocol::decodeRequest(raw_frame);
    if (!request.has_value()) {
        const bool unrecoverable =
            request.error().code ==
            protocol::DecodeErrorCode::invalid_frame_length;
        const std::uint64_t ref_seq =
            unrecoverable ? 0 : request.error().client_msg_seq.value_or(0);
        return makeRejectedOutput(session_id, ref_seq,
                                  protocol::RejectionReason::malformed_request,
                                  unrecoverable);
    }

    // 2. Map wire request into a matching-core command
    const MappedRequest mapped = mapWireRequest(*request, symbol_table_);

    // 3. Assign monotonic sequence number and capture arrival time once
    const sequencer::CommandStamp stamp = sequencer_.nextStamp();

    // 4. Hand the command to the OS journal before mutating matching state
    const auto append_result = journal_.append(journal::JournalRecord{
        .sequence = stamp.sequence,
        .timestamp = stamp.timestamp,
        .command = mapped.command,
    });
    if (!append_result.has_value()) {
        PipelineOutput output = makeRejectedOutput(
            session_id, mapped.client_msg_seq,
            protocol::RejectionReason::journal_write_failed);
        output.triggering_trader_id = mapped.triggering_trader_id;
        return output;
    }

    // 5. Execute in MatchingEngine and encode responses + trade reports
    PipelineOutput output = executeAndEncode(
        session_id, mapped, stamp, symbol_table_, matching_state_);
    output.triggering_trader_id = mapped.triggering_trader_id;
    return output;
}

}  // namespace stock_exchange::app

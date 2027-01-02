#include <stock_exchange/app/exchange_server.hpp>

#include <utility>

namespace stock_exchange::app {

ExchangeServer::ExchangeServer(gateway::Gateway& gateway,
                               ExchangePipeline& pipeline)
    : gateway_(gateway), pipeline_(pipeline) {
    /* Installs disconnect cleanup so stale SessionIds never receive later trades. */
    gateway_.setDisconnectHandler([this](gateway::SessionId session_id) {
        session_router_.unbindSession(session_id);
    });
}

// --- Live event loop ---

std::expected<bool, gateway::GatewayError> ExchangeServer::runOnce(
    std::chrono::milliseconds timeout) {
    /* Processes one round of epoll gateway events and routes all resulting frames. */
    return gateway_.processEvents(
        timeout, [this](gateway::SessionId session_id, gateway::Frame frame) {
            handleIncomingFrame(session_id, std::move(frame));
        });
}

void ExchangeServer::handleIncomingFrame(gateway::SessionId session_id,
                                         gateway::Frame frame) {
    /* Passes one complete inbound frame through the pipeline and delivers outputs. */
    const PipelineOutput output = pipeline_.handleFrame(session_id, frame);
    if (output.triggering_trader_id.has_value()) {
        session_router_.bind(session_id, *output.triggering_trader_id);
    }
    deliverOutput(session_id, output);
}

void ExchangeServer::deliverOutput(gateway::SessionId session_id,
                                   const PipelineOutput& output) {
    /* Sends correlated replies and live trade reports; drops unrecoverable sessions. */
    for (const SessionMessage& message : output.session_messages) {
        gateway_.sendFrame(static_cast<gateway::SessionId>(message.session_id),
                           message.frame);
    }
    for (const TraderMessage& report : output.trade_reports) {
        if (const auto target = session_router_.findSession(report.trader_id)) {
            gateway_.sendFrame(*target, report.frame);
        }
    }
    if (output.close_connection) {
        gateway_.closeSession(session_id);
    }
}

}  // namespace stock_exchange::app

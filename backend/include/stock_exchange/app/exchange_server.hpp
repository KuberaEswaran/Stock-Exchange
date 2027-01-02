#pragma once

#include <chrono>
#include <expected>

#include <stock_exchange/app/exchange_pipeline.hpp>
#include <stock_exchange/app/session_router.hpp>
#include <stock_exchange/gateway/gateway.hpp>

namespace stock_exchange::app {

// Connects Gateway TCP framing to ExchangePipeline and routes responses back.
// Trades for disconnected traders remain recorded in journal/state; live delivery is skipped.
//
// Live loop: runOnce() -> Gateway reads frame -> ExchangePipeline::handleFrame()
//                      -> bind session -> send reply + TradeReports -> [closeSession()]
class ExchangeServer {
public:
    ExchangeServer(gateway::Gateway& gateway, ExchangePipeline& pipeline);

    std::expected<bool, gateway::GatewayError> runOnce(
        std::chrono::milliseconds timeout);

private:
    void handleIncomingFrame(gateway::SessionId session_id,
                             gateway::Frame frame);
    void deliverOutput(gateway::SessionId session_id,
                       const PipelineOutput& output);

    gateway::Gateway& gateway_;
    ExchangePipeline& pipeline_;
    SessionRouter session_router_;
};

}  // namespace stock_exchange::app

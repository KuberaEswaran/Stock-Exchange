#include <stock_exchange/app/session_router.hpp>

namespace stock_exchange::app {

void SessionRouter::bind(gateway::SessionId session_id,
                         matching_core::TraderId trader_id) {
    /* Associates session_id with trader_id, replacing any stale mapping on either side. */
    if (const auto old_trader = session_to_trader_.find(session_id);
        old_trader != session_to_trader_.end()) {
        trader_to_session_.erase(old_trader->second);
        session_to_trader_.erase(old_trader);
    }
    if (const auto old_session = trader_to_session_.find(trader_id);
        old_session != trader_to_session_.end()) {
        session_to_trader_.erase(old_session->second);
        trader_to_session_.erase(old_session);
    }
    session_to_trader_.emplace(session_id, trader_id);
    trader_to_session_.emplace(trader_id, session_id);
}

void SessionRouter::unbindSession(gateway::SessionId session_id) {
    /* Clears routing state for a disconnected session without touching matching state. */
    const auto it = session_to_trader_.find(session_id);
    if (it == session_to_trader_.end()) {
        return;
    }
    const matching_core::TraderId trader_id = it->second;
    session_to_trader_.erase(it);
    const auto trader_it = trader_to_session_.find(trader_id);
    if (trader_it != trader_to_session_.end() &&
        trader_it->second == session_id) {
        trader_to_session_.erase(trader_it);
    }
}

std::optional<gateway::SessionId> SessionRouter::findSession(
    matching_core::TraderId trader_id) const {
    /* Returns the active SessionId for trader_id, or empty if disconnected. */
    const auto it = trader_to_session_.find(trader_id);
    if (it == trader_to_session_.end()) {
        return std::nullopt;
    }
    return it->second;
}

}  // namespace stock_exchange::app

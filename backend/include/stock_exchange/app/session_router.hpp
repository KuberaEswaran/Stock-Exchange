#pragma once

#include <optional>
#include <unordered_map>

#include <stock_exchange/gateway/gateway.hpp>
#include <stock_exchange/matching_core/domain_types.hpp>

namespace stock_exchange::app {

// Maps active TCP SessionId <-> trusted TraderId for response routing ONLY.
// Disconnecting clears routing metadata and never cancels orders or alters ownership.
class SessionRouter {
public:
    void bind(gateway::SessionId session_id,
              matching_core::TraderId trader_id);
    void unbindSession(gateway::SessionId session_id);
    std::optional<gateway::SessionId> findSession(
        matching_core::TraderId trader_id) const;

private:
    std::unordered_map<gateway::SessionId, matching_core::TraderId>
        session_to_trader_;
    std::unordered_map<matching_core::TraderId, gateway::SessionId>
        trader_to_session_;
};

}  // namespace stock_exchange::app

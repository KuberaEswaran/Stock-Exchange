#pragma once

#include <stock_exchange/protocol/messages.hpp>

namespace stock_exchange::protocol {

// --- Encode flow (response structs -> big-endian wire frames) ---

Frame encodeAccepted(const AcceptedResponse& response);
Frame encodeRejected(const RejectedResponse& response);
Frame encodeCancelled(const CancelledResponse& response);
Frame encodeModified(const ModifiedResponse& response);
Frame encodeTradeReport(const TradeReportResponse& response);

}  // namespace stock_exchange::protocol

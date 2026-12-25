#pragma once

#include <stock_exchange/protocol/messages.hpp>

namespace stock_exchange::protocol {

Frame encodeAccepted(const AcceptedResponse& response);
Frame encodeRejected(const RejectedResponse& response);

}  // namespace stock_exchange::protocol

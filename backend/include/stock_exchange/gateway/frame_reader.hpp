#pragma once

#include <cstdint>
#include <expected>
#include <vector>

#include <stock_exchange/gateway/gateway.hpp>

namespace stock_exchange::gateway {

enum class SocketReadStatus {
    bytes_read,
    would_block,
    peer_closed,
};

std::expected<SocketReadStatus, GatewayError> readAvailableBytes(
    int client_fd, std::vector<std::uint8_t>& buffer);

// Leaves any incomplete trailing bytes in buffer for the next socket read.
void dispatchCompleteFrames(std::vector<std::uint8_t>& buffer,
                            SessionId session_id,
                            const FrameHandler& frame_handler);

}  // namespace stock_exchange::gateway

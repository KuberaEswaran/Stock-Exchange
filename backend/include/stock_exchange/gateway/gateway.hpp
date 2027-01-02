#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

#include <stock_exchange/gateway/gateway_config.hpp>
#include <stock_exchange/gateway/gateway_error.hpp>

namespace stock_exchange::gateway {

// Connection-scoped routing ID only (not order ownership).
using SessionId = std::uint32_t;
using Frame = std::vector<std::uint8_t>;
using FrameHandler = std::function<void(SessionId, Frame)>;
using DisconnectHandler = std::function<void(SessionId)>;

// Non-blocking epoll TCP gateway delivering length-prefixed frames both ways.
//
// Inbound flow:  start() -> processEvents() -> frame_handler(session_id, frame)
// Outbound flow: sendFrame(session_id, frame) -> [EPOLLOUT drains buffer] -> [closeSession()]
class Gateway {
public:
    explicit Gateway(GatewayConfig config = {});
    ~Gateway();

    Gateway(const Gateway&) = delete;
    Gateway& operator=(const Gateway&) = delete;

    std::expected<void, GatewayError> start();
    // Returns the OS-assigned port when configured as zero.
    std::expected<std::uint16_t, GatewayError> listeningPort() const;
    void setDisconnectHandler(DisconnectHandler disconnect_handler);
    // Returns false if no event was handled before timeout.
    std::expected<bool, GatewayError> processEvents(
        std::chrono::milliseconds timeout, const FrameHandler& frame_handler);
    // Queues or sends a frame; returns false if disconnected or dropped as slow client.
    bool sendFrame(SessionId session_id, std::span<const std::uint8_t> frame);
    void closeSession(SessionId session_id);
    void close() noexcept;

private:
    class ClientConnection;

    std::optional<GatewayError> validateProcessRequest(
        std::chrono::milliseconds timeout,
        const FrameHandler& frame_handler) const;
    std::expected<bool, GatewayError> dispatchEvent(
        int event_fd, std::uint32_t events, const FrameHandler& frame_handler);
    std::expected<bool, GatewayError> acceptClient();
    std::expected<void, GatewayError> addClientConnection(int client_fd);
    void removeClientConnection(int client_fd);
    std::expected<bool, GatewayError> handleClientEvent(
        int client_fd, std::uint32_t events, const FrameHandler& frame_handler);
    bool flushWriteBuffer(int client_fd, ClientConnection& connection);
    bool deliverBufferedFrames(int client_fd,
                               SessionId session_id,
                               const FrameHandler& frame_handler);

    GatewayConfig config_;
    int listening_socket_{-1};
    int epoll_descriptor_{-1};
    SessionId next_session_id_{1};
    DisconnectHandler disconnect_handler_;
    std::unordered_map<int, std::unique_ptr<ClientConnection>>
        client_connections_;
    std::unordered_map<SessionId, int> session_to_fd_;
};

}  // namespace stock_exchange::gateway

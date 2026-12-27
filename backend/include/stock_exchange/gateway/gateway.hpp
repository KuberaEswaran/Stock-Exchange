#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

#include <stock_exchange/gateway/gateway_config.hpp>
#include <stock_exchange/gateway/gateway_error.hpp>

namespace stock_exchange::gateway {

// Connection-scoped routing ID only (not order ownership).
using SessionId = std::uint32_t;
using Frame = std::vector<std::uint8_t>;
using FrameHandler = std::function<void(SessionId, Frame)>;

// Non-blocking epoll TCP ingress delivering complete length-prefixed frames.
class Gateway {
public:
    explicit Gateway(GatewayConfig config = {});
    ~Gateway();

    Gateway(const Gateway&) = delete;
    Gateway& operator=(const Gateway&) = delete;

    std::expected<void, GatewayError> start();
    // Returns the OS-assigned port when configured as zero.
    std::expected<std::uint16_t, GatewayError> listeningPort() const;
    // Returns false if no event was handled before timeout.
    std::expected<bool, GatewayError> processEvents(
        std::chrono::milliseconds timeout, const FrameHandler& frame_handler);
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
    std::expected<bool, GatewayError> handleClientEvent(
        int client_fd, std::uint32_t events, const FrameHandler& frame_handler);

    GatewayConfig config_;
    int listening_socket_{-1};
    int epoll_descriptor_{-1};
    SessionId next_session_id_{1};
    std::unordered_map<int, std::unique_ptr<ClientConnection>>
        client_connections_;
};

}  // namespace stock_exchange::gateway

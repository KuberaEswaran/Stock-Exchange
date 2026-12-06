#pragma once

#include <cstdint>
#include <expected>
#include <memory>

#include <stock_exchange/client/protocol/binary_frame_encoder.hpp>
#include <stock_exchange/client/transport/tcp_client_config.hpp>
#include <stock_exchange/client/transport/tcp_error.hpp>

namespace stock_exchange::client {

// Owns one synchronous TCP connection and exposes the client transport API.
// Socket state remains private so callers see only protocol operations.
class TcpClient {
public:
    explicit TcpClient(TcpClientConfig config = {});
    ~TcpClient();

    TcpClient(const TcpClient&) = delete;
    TcpClient& operator=(const TcpClient&) = delete;

    std::expected<void, TcpError> connect();
    std::expected<void, TcpError> send(const BinaryFrame& frame);
    std::expected<BinaryFrame, TcpError> receive();
    void close() noexcept;

private:
    class SocketOwner;

    TcpClientConfig config;
    std::unique_ptr<SocketOwner> socket;
};

}  // namespace stock_exchange::client

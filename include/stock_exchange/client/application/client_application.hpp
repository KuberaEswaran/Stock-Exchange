#pragma once

#include <expected>

#include <stock_exchange/client/application/client_order_pipeline.hpp>
#include <stock_exchange/client/transport/tcp_client.hpp>

namespace stock_exchange::client {

class ClientApplication {
public:
    ClientApplication(ClientOrderPipeline& order_pipeline,
                      TcpClient& tcp_client);

    // Sends one order frame and returns the complete response frame.
    std::expected<BinaryFrame, TcpError> run();

private:
    ClientOrderPipeline& order_pipeline;
    TcpClient& tcp_client;
};

}  // namespace stock_exchange::client

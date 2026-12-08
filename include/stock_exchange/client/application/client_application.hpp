#pragma once

#include <expected>

#include <stock_exchange/client/application/client_order_pipeline.hpp>
#include <stock_exchange/client/transport/tcp_client.hpp>

namespace stock_exchange::client {

class ClientApplication {
public:
    ClientApplication(ClientOrderPipeline& order_pipeline,
                      TcpClient& tcp_client);

    std::expected<void, TcpError> run();

private:
    ClientOrderPipeline& order_pipeline;
    TcpClient& tcp_client;
};

}  // namespace stock_exchange::client

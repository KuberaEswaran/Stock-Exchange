#include <stock_exchange/client/application/client_application.hpp>

namespace stock_exchange::client {

ClientApplication::ClientApplication(ClientOrderPipeline& order_pipeline,
                                     TcpClient& tcp_client)
    : order_pipeline(order_pipeline), tcp_client(tcp_client) {}

std::expected<void, TcpError> ClientApplication::run() {
    const BinaryFrame frame = order_pipeline.run();

    const auto connection_result = tcp_client.connect();
    if (!connection_result) {
        return std::unexpected(connection_result.error());
    }

    const auto send_result = tcp_client.send(frame);
    if (!send_result) {
        tcp_client.close();
        return std::unexpected(send_result.error());
    }

    tcp_client.close();
    return {};
}

}  // namespace stock_exchange::client

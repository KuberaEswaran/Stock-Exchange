#include <stock_exchange/client/application/client_application.hpp>

namespace stock_exchange::client {

ClientApplication::ClientApplication(ClientOrderPipeline& order_pipeline,
                                     TcpClient& tcp_client)
    : order_pipeline(order_pipeline), tcp_client(tcp_client) {
    /* Stores references to the order pipeline and TCP transport client. */
}

std::expected<BinaryFrame, TcpError> ClientApplication::run() {
    /* Encodes one order, sends it over TCP, and waits for the response frame. */

    // 1. Read and encode one order from the pipeline
    const BinaryFrame frame = order_pipeline.run();

    // 2. Connect to the exchange server
    const auto connection_result = tcp_client.connect();
    if (!connection_result) {
        return std::unexpected(connection_result.error());
    }

    // 3. Send the request frame
    const auto send_result = tcp_client.send(frame);
    if (!send_result) {
        tcp_client.close();
        return std::unexpected(send_result.error());
    }

    // 4. Receive the correlated response frame before closing
    const auto response = tcp_client.receive();
    tcp_client.close();
    return response;
}

}  // namespace stock_exchange::client

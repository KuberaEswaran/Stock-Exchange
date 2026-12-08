#include <cstdlib>
#include <iostream>

#include <stock_exchange/client/application/client_application.hpp>
#include <stock_exchange/client/application/client_order_pipeline.hpp>
#include <stock_exchange/client/transport/tcp_client.hpp>

int main() {
    stock_exchange::client::OrderInputReader input_reader{std::cin, std::cout};
    const stock_exchange::client::BinaryFrameEncoder frame_encoder;
    stock_exchange::client::ClientOrderPipeline order_pipeline{
        input_reader, frame_encoder};
    stock_exchange::client::TcpClient tcp_client;
    stock_exchange::client::ClientApplication application{order_pipeline,
                                                           tcp_client};

    const auto result = application.run();
    if (!result) {
        std::cerr << "TCP " << result.error().operation
                  << " failed: " << result.error().message << '\n';
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}

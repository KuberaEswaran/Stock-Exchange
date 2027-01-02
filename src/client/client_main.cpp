#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>

#include <stock_exchange/client/application/client_application.hpp>
#include <stock_exchange/client/application/client_order_pipeline.hpp>
#include <stock_exchange/client/transport/tcp_client.hpp>
#include <stock_exchange/client/transport/tcp_client_config.hpp>

namespace {

void printResponseSummary(const stock_exchange::client::BinaryFrame& frame,
                          std::ostream& output) {
    /* Prints a short readable summary for Accepted, Rejected, or other frames. */
    if (frame.size() < 12) {
        output << "Received short response (" << frame.size() << " bytes)\n";
        return;
    }
    const std::uint8_t message_type = frame[2];
    if (message_type == 2 && frame.size() == 20) {
        std::uint64_t order_id = 0;
        for (std::size_t index = 12; index < 20; ++index) {
            order_id = (order_id << 8U) | frame[index];
        }
        output << "Accepted order_id=" << order_id << '\n';
        return;
    }
    if (message_type == 3 && frame.size() == 13) {
        output << "Rejected reason_code=" << static_cast<int>(frame[12]) << '\n';
        return;
    }
    output << "Response message_type=" << static_cast<int>(message_type)
           << " (" << frame.size() << " bytes)\n";
}

}  // namespace

int main() {
    stock_exchange::client::OrderInputReader input_reader{std::cin, std::cout};
    const stock_exchange::client::BinaryFrameEncoder frame_encoder;
    const stock_exchange::client::TcpClientConfig client_config{
        .trader_id = 1,
    };
    stock_exchange::client::ClientOrderPipeline order_pipeline{
        input_reader, frame_encoder};
    stock_exchange::client::TcpClient tcp_client{client_config};
    stock_exchange::client::ClientApplication application{order_pipeline,
                                                           tcp_client};

    const auto result = application.run();
    if (!result) {
        std::cerr << "TCP " << result.error().operation
                  << " failed: " << result.error().message << '\n';
        return EXIT_FAILURE;
    }

    printResponseSummary(*result, std::cout);
    return EXIT_SUCCESS;
}

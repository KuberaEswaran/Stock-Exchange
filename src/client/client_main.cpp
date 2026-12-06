#include <iostream>

#include <stock_exchange/client/application/client_order_pipeline.hpp>

int main() {
    stock_exchange::client::OrderInputReader input_reader{std::cin, std::cout};
    const stock_exchange::client::BinaryFrameEncoder frame_encoder;
    stock_exchange::client::ClientOrderPipeline pipeline{
        input_reader, frame_encoder};
    const stock_exchange::client::BinaryFrame binary_frame = pipeline.run();
    (void)binary_frame;

    return 0;
}

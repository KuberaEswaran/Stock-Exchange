#include <stock_exchange/client/application/client_order_pipeline.hpp>

namespace stock_exchange::client {

ClientOrderPipeline::ClientOrderPipeline(
    OrderInputReader& input_reader,
    const BinaryFrameEncoder& frame_encoder)
    : input_reader(input_reader), frame_encoder(frame_encoder) {}

BinaryFrame ClientOrderPipeline::run() {
    const OrderRequest request = input_reader.getInput();
    return frame_encoder.encode(request);
}

}  // namespace stock_exchange::client

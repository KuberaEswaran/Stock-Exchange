#include <stock_exchange/client/application/client_order_pipeline.hpp>

namespace stock_exchange::client {

ClientOrderPipeline::ClientOrderPipeline(
    OrderInputReader& input_reader,
    const BinaryFrameEncoder& frame_encoder)
    : input_reader(input_reader),
      frame_encoder(frame_encoder) {
    /* Stores input reader and encoder for outgoing orders. */
}

BinaryFrame ClientOrderPipeline::run() {
    /* Reads one terminal order, attaches configured TraderId, and encodes it. */
    OrderRequest request = input_reader.getInput();
    request.trader_id = trader_id;
    return frame_encoder.encode(request);
}

}  // namespace stock_exchange::client

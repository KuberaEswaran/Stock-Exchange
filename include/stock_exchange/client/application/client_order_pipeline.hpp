#pragma once

#include <stock_exchange/client/protocol/binary_frame_encoder.hpp>
#include <stock_exchange/client/cli/order_input_reader.hpp>

namespace stock_exchange::client {

class ClientOrderPipeline {
public:
    ClientOrderPipeline(OrderInputReader& input_reader,
                        const BinaryFrameEncoder& frame_encoder);

    BinaryFrame run();

private:
    OrderInputReader& input_reader;
    const BinaryFrameEncoder& frame_encoder;
    matching_core::TraderId trader_id{1};
};

}  // namespace stock_exchange::client

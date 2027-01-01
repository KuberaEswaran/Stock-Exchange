#include <gtest/gtest.h>

#include <stdexcept>
#include <sstream>
#include <string>

#include <stock_exchange/client/application/client_order_pipeline.hpp>

namespace stock_exchange::client {
namespace {

TEST(ClientOrderPipelineTest, RunReadsOrderAndReturnsEncodedFrame) {
    std::istringstream input{"buy AAPL 100 10 42"};
    std::ostringstream output;
    OrderInputReader input_reader{input, output};
    const BinaryFrameEncoder frame_encoder;
    ClientOrderPipeline pipeline{input_reader, frame_encoder};

    const BinaryFrame frame = pipeline.run();

    const BinaryFrame expected{
        0, 47,
        1, 1,
        0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 1,
        0,
        0x41, 0x41, 0x50, 0x4C,
        0, 0, 0, 0, 0, 0, 0, 100,
        0, 0, 0, 0, 0, 0, 0, 10,
        0, 0, 0, 0, 0, 0, 0, 42,
    };

    EXPECT_EQ(frame, expected);
    EXPECT_NE(output.str().find("Order>"), std::string::npos);
}

TEST(ClientOrderPipelineTest, RunPropagatesInvalidInput) {
    std::istringstream input{"hold AAPL 100 10 42"};
    std::ostringstream output;
    OrderInputReader input_reader{input, output};
    const BinaryFrameEncoder frame_encoder;
    ClientOrderPipeline pipeline{input_reader, frame_encoder};

    EXPECT_THROW(pipeline.run(), std::invalid_argument);
}

}  // namespace
}  // namespace stock_exchange::client

#include <gtest/gtest.h>

#include <stock_exchange/gateway/gateway_config.hpp>

namespace stock_exchange::gateway {
namespace {

TEST(GatewayConfigTest, DefaultConfig_UsesLoopbackEndpoint) {
    const GatewayConfig config;

    EXPECT_EQ(config.bind_address, "127.0.0.1");
    EXPECT_EQ(config.port, 9000);
    EXPECT_EQ(config.listen_backlog, SOMAXCONN);
}

TEST(GatewayConfigTest, CustomConfig_PreservesSpecifiedValues) {
    const GatewayConfig config{
        .bind_address = "0.0.0.0",
        .port = 9100,
        .listen_backlog = 32,
    };

    EXPECT_EQ(config.bind_address, "0.0.0.0");
    EXPECT_EQ(config.port, 9100);
    EXPECT_EQ(config.listen_backlog, 32);
}

}  // namespace
}  // namespace stock_exchange::gateway

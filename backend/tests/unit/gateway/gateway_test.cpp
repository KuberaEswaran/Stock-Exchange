#include <gtest/gtest.h>

#include <cerrno>

#include <stock_exchange/gateway/gateway.hpp>

namespace stock_exchange::gateway {
namespace {

TEST(GatewayTest, StartWithLoopbackAndEphemeralPort_StartsListening) {
    Gateway gateway{GatewayConfig{
        .bind_address = "127.0.0.1",
        .port = 0,
    }};

    const auto result = gateway.start();

    EXPECT_TRUE(result.has_value());
}

TEST(GatewayTest, StartWithInvalidAddress_ReturnsResolutionError) {
    Gateway gateway{GatewayConfig{
        .bind_address = "999.999.999.999",
        .port = 9000,
    }};

    const auto result = gateway.start();

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().operation, "resolve");
    EXPECT_FALSE(result.error().message.empty());
}

TEST(GatewayTest, StartWithNonPositiveBacklog_ReturnsError) {
    Gateway gateway{GatewayConfig{
        .bind_address = "127.0.0.1",
        .port = 0,
        .listen_backlog = 0,
    }};

    const auto result = gateway.start();

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().operation, "listen");
    EXPECT_EQ(result.error().system_error, EINVAL);
}

TEST(GatewayTest, StartWhenAlreadyListening_ReturnsError) {
    Gateway gateway{GatewayConfig{
        .bind_address = "127.0.0.1",
        .port = 0,
    }};
    ASSERT_TRUE(gateway.start().has_value());

    const auto result = gateway.start();

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().operation, "start");
    EXPECT_EQ(result.error().system_error, EALREADY);
}

TEST(GatewayTest, CloseAllowsGatewayToRestart) {
    Gateway gateway{GatewayConfig{
        .bind_address = "127.0.0.1",
        .port = 0,
    }};
    ASSERT_TRUE(gateway.start().has_value());

    gateway.close();

    EXPECT_TRUE(gateway.start().has_value());
}

}  // namespace
}  // namespace stock_exchange::gateway

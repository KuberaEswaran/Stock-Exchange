#include <gtest/gtest.h>

#include <cerrno>
#include <chrono>
#include <cstdint>

#include <stock_exchange/gateway/gateway.hpp>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace stock_exchange::gateway {
namespace {

class ClientSocket {
public:
    explicit ClientSocket(int socket) : socket_(socket) {}
    ~ClientSocket() {
        if (socket_ >= 0) {
            ::close(socket_);
        }
    }

    ClientSocket(const ClientSocket&) = delete;
    ClientSocket& operator=(const ClientSocket&) = delete;

    int get() const { return socket_; }

private:
    int socket_;
};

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

TEST(GatewayTest, AcceptOneClientWhenListenerReady_AcceptsAndRetainsConnection) {
    Gateway gateway{GatewayConfig{
        .bind_address = "127.0.0.1",
        .port = 0,
    }};
    ASSERT_TRUE(gateway.start().has_value());
    const auto listening_port = gateway.listeningPort();
    ASSERT_TRUE(listening_port.has_value());

    ClientSocket client{socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)};
    ASSERT_GE(client.get(), 0);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    server_address.sin_port = htons(*listening_port);
    ASSERT_EQ(connect(client.get(),
                      reinterpret_cast<sockaddr*>(&server_address),
                      sizeof(server_address)),
              0);

    const auto result =
        gateway.acceptOneClient(std::chrono::milliseconds{1000});

    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(*result);

    gateway.close();

    pollfd client_readiness{.fd = client.get(), .events = POLLIN};
    ASSERT_EQ(poll(&client_readiness, 1, 1000), 1);
    char received_byte{};
    EXPECT_EQ(recv(client.get(), &received_byte, sizeof(received_byte), 0), 0);
}

TEST(GatewayTest, AcceptOneClientWithoutConnection_TimesOut) {
    Gateway gateway{GatewayConfig{
        .bind_address = "127.0.0.1",
        .port = 0,
    }};
    ASSERT_TRUE(gateway.start().has_value());

    const auto result =
        gateway.acceptOneClient(std::chrono::milliseconds{0});

    ASSERT_TRUE(result.has_value());
    EXPECT_FALSE(*result);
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

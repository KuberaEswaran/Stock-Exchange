#include <gtest/gtest.h>

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <utility>
#include <vector>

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

    void close() noexcept {
        if (socket_ >= 0) {
            ::close(socket_);
            socket_ = -1;
        }
    }

private:
    int socket_;
};

int connect_client(int client_socket, std::uint16_t listening_port) {
    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    server_address.sin_port = htons(listening_port);
    return connect(client_socket, reinterpret_cast<sockaddr*>(&server_address),
                   sizeof(server_address));
}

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

TEST(GatewayTest, ProcessOneEventWhenClientConnects_AcceptsAndRetainsConnection) {
    Gateway gateway{GatewayConfig{
        .bind_address = "127.0.0.1",
        .port = 0,
    }};
    ASSERT_TRUE(gateway.start().has_value());
    const auto listening_port = gateway.listeningPort();
    ASSERT_TRUE(listening_port.has_value());

    ClientSocket client{socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)};
    ASSERT_GE(client.get(), 0);

    ASSERT_EQ(connect_client(client.get(), *listening_port), 0);

    const auto result = gateway.processOneEvent(
        std::chrono::milliseconds{1000}, [](SessionId, Frame) {});

    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(*result);

    gateway.close();

    pollfd client_readiness{.fd = client.get(), .events = POLLIN};
    ASSERT_EQ(poll(&client_readiness, 1, 1000), 1);
    char received_byte{};
    EXPECT_EQ(recv(client.get(), &received_byte, sizeof(received_byte), 0), 0);
}

TEST(GatewayTest, ProcessOneEventWithoutConnections_TimesOut) {
    Gateway gateway{GatewayConfig{
        .bind_address = "127.0.0.1",
        .port = 0,
    }};
    ASSERT_TRUE(gateway.start().has_value());

    const auto result = gateway.processOneEvent(
        std::chrono::milliseconds{0}, [](SessionId, Frame) {});

    ASSERT_TRUE(result.has_value());
    EXPECT_FALSE(*result);
}

TEST(GatewayTest, ProcessOneEventWithFragmentedFrame_DispatchesAfterComplete) {
    Gateway gateway{GatewayConfig{
        .bind_address = "127.0.0.1",
        .port = 0,
    }};
    ASSERT_TRUE(gateway.start().has_value());
    const auto listening_port = gateway.listeningPort();
    ASSERT_TRUE(listening_port.has_value());

    ClientSocket client{socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)};
    ASSERT_GE(client.get(), 0);
    ASSERT_EQ(connect_client(client.get(), *listening_port), 0);

    std::vector<std::pair<SessionId, Frame>> received_frames;
    const auto frame_handler = [&received_frames](SessionId session_id,
                                                  Frame frame) {
        received_frames.emplace_back(session_id, std::move(frame));
    };

    ASSERT_TRUE(gateway.processOneEvent(std::chrono::milliseconds{1000},
                                        frame_handler)
                    .value());

    const Frame frame{0x00, 0x04, 0xA1, 0xB2, 0xC3, 0xD4};
    ASSERT_EQ(send(client.get(), frame.data(), 1, 0), 1);
    const auto first_partial_read =
        gateway.processOneEvent(std::chrono::milliseconds{1000}, frame_handler);
    ASSERT_TRUE(first_partial_read.has_value());
    EXPECT_TRUE(*first_partial_read);
    EXPECT_TRUE(received_frames.empty());

    ASSERT_EQ(send(client.get(), frame.data() + 1, 2, 0), 2);
    const auto second_partial_read =
        gateway.processOneEvent(std::chrono::milliseconds{1000}, frame_handler);
    ASSERT_TRUE(second_partial_read.has_value());
    EXPECT_TRUE(*second_partial_read);
    EXPECT_TRUE(received_frames.empty());

    ASSERT_EQ(send(client.get(), frame.data() + 3, 3, 0), 3);
    const auto completed_read =
        gateway.processOneEvent(std::chrono::milliseconds{1000}, frame_handler);

    ASSERT_TRUE(completed_read.has_value());
    EXPECT_TRUE(*completed_read);
    ASSERT_EQ(received_frames.size(), 1);
    EXPECT_EQ(received_frames[0].first, 1);
    EXPECT_EQ(received_frames[0].second, frame);
}

TEST(GatewayTest, ProcessOneEventWithCoalescedFrames_DispatchesEachFrame) {
    Gateway gateway{GatewayConfig{
        .bind_address = "127.0.0.1",
        .port = 0,
    }};
    ASSERT_TRUE(gateway.start().has_value());
    const auto listening_port = gateway.listeningPort();
    ASSERT_TRUE(listening_port.has_value());

    ClientSocket client{socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)};
    ASSERT_GE(client.get(), 0);
    ASSERT_EQ(connect_client(client.get(), *listening_port), 0);

    std::vector<std::pair<SessionId, Frame>> received_frames;
    const auto frame_handler = [&received_frames](SessionId session_id,
                                                  Frame frame) {
        received_frames.emplace_back(session_id, std::move(frame));
    };

    ASSERT_TRUE(gateway.processOneEvent(std::chrono::milliseconds{1000},
                                        frame_handler)
                    .value());

    const Frame coalesced_frames{
        0x00, 0x02, 0xA1, 0xB2, 0x00, 0x01, 0xC3};
    ASSERT_EQ(send(client.get(), coalesced_frames.data(),
                   coalesced_frames.size(), 0),
              static_cast<ssize_t>(coalesced_frames.size()));

    const auto result =
        gateway.processOneEvent(std::chrono::milliseconds{1000}, frame_handler);

    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(*result);
    ASSERT_EQ(received_frames.size(), 2);
    EXPECT_EQ(received_frames[0].first, received_frames[1].first);
    EXPECT_EQ(received_frames[0].second, (Frame{0x00, 0x02, 0xA1, 0xB2}));
    EXPECT_EQ(received_frames[1].second, (Frame{0x00, 0x01, 0xC3}));
}

TEST(GatewayTest, ProcessOneEventWhenClientDisconnects_ReleasesConnection) {
    Gateway gateway{GatewayConfig{
        .bind_address = "127.0.0.1",
        .port = 0,
    }};
    ASSERT_TRUE(gateway.start().has_value());
    const auto listening_port = gateway.listeningPort();
    ASSERT_TRUE(listening_port.has_value());

    ClientSocket client{socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)};
    ASSERT_GE(client.get(), 0);
    ASSERT_EQ(connect_client(client.get(), *listening_port), 0);

    const auto accepted = gateway.processOneEvent(
        std::chrono::milliseconds{1000}, [](SessionId, Frame) {});
    ASSERT_TRUE(accepted.has_value());
    ASSERT_TRUE(*accepted);

    client.close();
    const auto disconnected = gateway.processOneEvent(
        std::chrono::milliseconds{1000}, [](SessionId, Frame) {});

    ASSERT_TRUE(disconnected.has_value());
    EXPECT_TRUE(*disconnected);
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

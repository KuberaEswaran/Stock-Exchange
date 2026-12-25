#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <string>
#include <thread>

#include <stock_exchange/client/transport/tcp_client.hpp>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace stock_exchange::client {
namespace {

using TestSocket = int;
constexpr TestSocket invalid_test_socket = -1;
void close_test_socket(TestSocket socket) { close(socket); }

enum class ServerBehavior { echo_chunked_response, disconnect, zero_length_frame };

// Provides a deterministic loopback peer for transport behavior tests.
// Responses are deliberately split across writes to exercise exact-read handling.
class LocalEchoServer {
public:
    // Creates a loopback listener with a deterministic peer behavior.
    // Binding port zero avoids collisions with other tests and processes.
    explicit LocalEchoServer(
        ServerBehavior server_behavior = ServerBehavior::echo_chunked_response)
        : behavior(server_behavior) {
        listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listener == invalid_test_socket) {
            return;
        }

        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = htons(0);
        if (bind(listener, reinterpret_cast<sockaddr*>(&address),
                 sizeof(address)) != 0 ||
            listen(listener, 1) != 0) {
            close_test_socket(listener);
            listener = invalid_test_socket;
            return;
        }

        sockaddr_in bound_address{};
        socklen_t address_length = sizeof(bound_address);
        if (getsockname(listener, reinterpret_cast<sockaddr*>(&bound_address),
                        &address_length) != 0) {
            close_test_socket(listener);
            listener = invalid_test_socket;
            return;
        }
        port_number = ntohs(bound_address.sin_port);
    }

    ~LocalEchoServer() {
        if (server_thread.joinable()) {
            server_thread.join();
        }
        if (listener != invalid_test_socket) {
            close_test_socket(listener);
        }
    }

    // Returns the ephemeral port selected by the operating system.
    // Tests use it to connect without relying on a fixed local port.
    std::uint16_t port() const { return port_number; }

    // Reports whether listener setup completed successfully.
    // A failed setup lets the test fail cleanly instead of blocking on accept.
    bool isReady() const { return listener != invalid_test_socket; }

    // Starts the peer thread and applies the configured disconnect or frame behavior.
    // The thread owns the accepted descriptor until its single deterministic exchange ends.
    void start() {
        server_thread = std::thread([this] {
            const TestSocket client =
                accept(listener, nullptr, nullptr);
            if (client == invalid_test_socket) {
                return;
            }

            if (behavior == ServerBehavior::disconnect) {
                close_test_socket(client);
                return;
            }
            if (behavior == ServerBehavior::zero_length_frame) {
                const std::array<char, 2> response{{0, 0}};
                send(client, response.data(), response.size(), 0);
                close_test_socket(client);
                return;
            }

            std::array<char, 3> request{};
            std::size_t received_bytes = 0;
            while (received_bytes < request.size()) {
                const int received =
                    recv(client, request.data() + received_bytes,
                         request.size() - received_bytes, 0);
                if (received <= 0) {
                    close_test_socket(client);
                    return;
                }
                received_bytes += static_cast<std::size_t>(received);
            }
            const std::array<char, 2> response_header{{0, 3}};
            const std::array<char, 3> response_payload{{9, 8, 7}};
            send(client, response_header.data(), response_header.size(), 0);
            send(client, response_payload.data(), response_payload.size(), 0);
            close_test_socket(client);
        });
    }

private:
    TestSocket listener{invalid_test_socket};
    std::uint16_t port_number{};
    std::thread server_thread;
    ServerBehavior behavior;
};

TEST(TcpClientTest, DefaultConfigUsesLocalDevelopmentEndpoint) {
    const TcpClientConfig config;

    EXPECT_EQ(config.host, "127.0.0.1");
    EXPECT_EQ(config.port, 9000);
    EXPECT_EQ(config.timeout, std::chrono::seconds{5});
    EXPECT_EQ(config.trader_id, 1);
}

TEST(TcpClientTest, CustomConfigStoresEndpointAndTimeout) {
    const TcpClientConfig config{
        .host = "localhost",
        .port = 9100,
        .timeout = std::chrono::milliseconds{250},
        .trader_id = 42,
    };

    EXPECT_EQ(config.host, "localhost");
    EXPECT_EQ(config.port, 9100);
    EXPECT_EQ(config.timeout, std::chrono::milliseconds{250});
    EXPECT_EQ(config.trader_id, 42);
}

TEST(TcpClientTest, SendBeforeConnectReturnsError) {
    TcpClient client;

    const auto result = client.send(BinaryFrame{1, 2, 3});

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().operation, "send");
}

TEST(TcpClientTest, ReceiveBeforeConnectReturnsError) {
    TcpClient client;

    const auto result = client.receive();

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().operation, "receive");
}

TEST(TcpClientTest, ConnectToUnavailablePortReturnsError) {
    TcpClient client{TcpClientConfig{
        .host = "127.0.0.1",
        .port = 1,
        .timeout = std::chrono::milliseconds{100},
    }};

    const auto result = client.connect();

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().operation, "connect");
}

TEST(TcpClientTest, ConnectSendReceiveAndCloseUsesLocalServer) {
    LocalEchoServer server;
    ASSERT_TRUE(server.isReady());
    server.start();

    TcpClient client{TcpClientConfig{
        .host = "127.0.0.1",
        .port = server.port(),
        .timeout = std::chrono::seconds{1},
    }};

    ASSERT_TRUE(client.connect().has_value());
    ASSERT_TRUE(client.send(BinaryFrame{1, 2, 3}).has_value());

    const auto response = client.receive();

    ASSERT_TRUE(response.has_value());
    EXPECT_EQ(*response, (BinaryFrame{0, 3, 9, 8, 7}));
    client.close();
    client.close();
}

TEST(TcpClientTest, ReceiveWhenPeerDisconnectsReturnsReceiveError) {
    LocalEchoServer server{ServerBehavior::disconnect};
    ASSERT_TRUE(server.isReady());
    server.start();

    TcpClient client{TcpClientConfig{
        .host = "127.0.0.1",
        .port = server.port(),
        .timeout = std::chrono::seconds{1},
    }};
    ASSERT_TRUE(client.connect().has_value());

    const auto result = client.receive();

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().operation, "receive");
}

TEST(TcpClientTest, ReceiveWithZeroLengthFrameReturnsReceiveError) {
    LocalEchoServer server{ServerBehavior::zero_length_frame};
    ASSERT_TRUE(server.isReady());
    server.start();

    TcpClient client{TcpClientConfig{
        .host = "127.0.0.1",
        .port = server.port(),
        .timeout = std::chrono::seconds{1},
    }};
    ASSERT_TRUE(client.connect().has_value());

    const auto result = client.receive();

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().operation, "receive");
}

TEST(TcpClientTest, CloseCanBeCalledRepeatedlyWithoutAffectingNextConnection) {
    LocalEchoServer first_server;
    ASSERT_TRUE(first_server.isReady());
    first_server.start();
    TcpClient client{TcpClientConfig{
        .host = "127.0.0.1",
        .port = first_server.port(),
        .timeout = std::chrono::seconds{1},
    }};
    ASSERT_TRUE(client.connect().has_value());
    client.close();
    client.close();

    LocalEchoServer second_server;
    ASSERT_TRUE(second_server.isReady());
    second_server.start();
    TcpClient next_client{TcpClientConfig{
        .host = "127.0.0.1",
        .port = second_server.port(),
        .timeout = std::chrono::seconds{1},
    }};
    ASSERT_TRUE(next_client.connect().has_value());
    ASSERT_TRUE(next_client.send(BinaryFrame{1, 2, 3}).has_value());
    EXPECT_TRUE(next_client.receive().has_value());
}

}  // namespace
}  // namespace stock_exchange::client

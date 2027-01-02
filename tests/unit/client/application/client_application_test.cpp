#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <sstream>
#include <thread>

#include <stock_exchange/client/application/client_application.hpp>
#include <stock_exchange/client/cli/order_input_reader.hpp>
#include <stock_exchange/client/protocol/binary_frame_encoder.hpp>
#include <stock_exchange/client/transport/tcp_client_config.hpp>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace stock_exchange::client {
namespace {

using TestSocket = int;
constexpr TestSocket invalid_test_socket = -1;

void close_test_socket(TestSocket socket_handle) {
    ::close(socket_handle);
}

bool receive_exactly(TestSocket socket_handle, std::uint8_t* buffer,
                     std::size_t byte_count) {
    std::size_t received_bytes = 0;
    while (received_bytes < byte_count) {
        const ssize_t received =
            ::recv(socket_handle, buffer + received_bytes,
                   byte_count - received_bytes, 0);
        if (received <= 0) {
            return false;
        }
        received_bytes += static_cast<std::size_t>(received);
    }
    return true;
}

class LocalFrameServer {
public:
    LocalFrameServer() {
        listener = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listener == invalid_test_socket) {
            return;
        }

        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = htons(0);
        if (::bind(listener, reinterpret_cast<sockaddr*>(&address),
                   sizeof(address)) != 0 ||
            ::listen(listener, 1) != 0) {
            close_test_socket(listener);
            listener = invalid_test_socket;
            return;
        }

        sockaddr_in bound_address{};
        socklen_t address_length = sizeof(bound_address);
        if (::getsockname(listener, reinterpret_cast<sockaddr*>(&bound_address),
                          &address_length) != 0) {
            close_test_socket(listener);
            listener = invalid_test_socket;
            return;
        }
        port_number = ntohs(bound_address.sin_port);
    }

    ~LocalFrameServer() {
        if (listener != invalid_test_socket) {
            close_test_socket(listener);
        }
    }

    bool is_ready() const { return listener != invalid_test_socket; }
    std::uint16_t port() const { return port_number; }

    BinaryFrame receive_frame_and_reply(const BinaryFrame& reply) {
        const TestSocket client = ::accept(listener, nullptr, nullptr);
        if (client == invalid_test_socket) {
            return {};
        }

        std::array<std::uint8_t, 2> header{};
        if (!receive_exactly(client, header.data(), header.size())) {
            close_test_socket(client);
            return {};
        }

        const std::size_t payload_size =
            (static_cast<std::size_t>(header[0]) << 8) |
            static_cast<std::size_t>(header[1]);
        BinaryFrame frame(header.begin(), header.end());
        frame.resize(header.size() + payload_size);
        if (!receive_exactly(client, frame.data() + header.size(),
                             payload_size)) {
            close_test_socket(client);
            return {};
        }

        if (!reply.empty()) {
            ::send(client, reply.data(), reply.size(), MSG_NOSIGNAL);
        }
        close_test_socket(client);
        return frame;
    }

private:
    TestSocket listener{invalid_test_socket};
    std::uint16_t port_number{};
};

TEST(ClientApplicationTest, Run_WithAvailableServer_SendsEncodedOrder) {
    LocalFrameServer server;
    ASSERT_TRUE(server.is_ready());

    std::istringstream input{"buy AAPL 100 10 42"};
    std::ostringstream output;
    OrderInputReader input_reader{input, output};
    const BinaryFrameEncoder frame_encoder;
    const TcpClientConfig client_config{
        .host = "127.0.0.1",
        .port = server.port(),
        .timeout = std::chrono::seconds{1},
    };
    ClientOrderPipeline order_pipeline{input_reader, frame_encoder};
    TcpClient tcp_client{client_config};
    ClientApplication application{order_pipeline, tcp_client};

    const BinaryFrame expected_reply{
        0x00, 0x12, 0x02, 0x01,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
    };
    BinaryFrame received_request;
    std::thread server_thread([&server, &expected_reply, &received_request]() {
        received_request = server.receive_frame_and_reply(expected_reply);
    });

    const auto result = application.run();
    server_thread.join();

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(*result, expected_reply);
    EXPECT_EQ(received_request,
              (BinaryFrame{
                  0, 47, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0,
                  0, 0, 0, 0, 0, 0, 0, 1,
                  0,
                  0x41, 0x41, 0x50, 0x4C,
                  0, 0, 0, 0, 0, 0, 0, 100, 0, 0, 0, 0, 0, 0, 0, 10,
                  0, 0, 0, 0, 0, 0, 0, 42,
              }));
}

TEST(ClientApplicationTest,
     Run_WithUnavailableServer_ReturnsConnectionError) {
    std::istringstream input{"buy AAPL 100 10 42"};
    std::ostringstream output;
    OrderInputReader input_reader{input, output};
    const BinaryFrameEncoder frame_encoder;
    ClientOrderPipeline order_pipeline{input_reader, frame_encoder};
    TcpClient tcp_client{TcpClientConfig{
        .host = "127.0.0.1",
        .port = 1,
        .timeout = std::chrono::milliseconds{100},
    }};
    ClientApplication application{order_pipeline, tcp_client};

    const auto result = application.run();

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().operation, "connect");
}

}  // namespace
}  // namespace stock_exchange::client

#include <stock_exchange/gateway/frame_reader.hpp>

#include <array>
#include <cerrno>
#include <cstddef>
#include <span>
#include <utility>

#include <sys/socket.h>

#include <stock_exchange/gateway/socket_utils.hpp>

namespace stock_exchange::gateway {
namespace {

constexpr std::size_t frame_header_size = sizeof(std::uint16_t);
constexpr std::size_t socket_read_buffer_size = 4096;

std::uint16_t readBodyLength(std::uint8_t high_byte, std::uint8_t low_byte) {
    /* Decodes a two-byte big-endian frame length prefix into host order. */
    const auto length =
        (static_cast<std::uint32_t>(high_byte) << 8U) |
        static_cast<std::uint32_t>(low_byte);
    return static_cast<std::uint16_t>(length);
}

}  // namespace

std::expected<SocketReadStatus, GatewayError> readAvailableBytes(
    int client_fd, std::vector<std::uint8_t>& buffer) {
    /* Reads one chunk of available bytes from a client socket into buffer.
     * Retries interrupted recv calls and reports close or would-block status. */

    // 1. Read into a fixed stack chunk, retrying if interrupted by a signal
    std::array<std::uint8_t, socket_read_buffer_size> chunk{};
    ssize_t bytes_read;
    do {
        bytes_read = recv(client_fd, chunk.data(), chunk.size(), 0);
    } while (bytes_read == -1 && errno == EINTR);

    // 2. Translate peer close, would-block, and real socket failures
    if (bytes_read == 0) {
        return SocketReadStatus::peer_closed;
    }
    if (bytes_read == -1) {
        const int error_code = errno;
        if (error_code == EAGAIN || error_code == EWOULDBLOCK) {
            return SocketReadStatus::would_block;
        }
        return std::unexpected(makeSocketError("recv", error_code));
    }

    // 3. Append only the bytes actually received to the connection buffer
    const auto chunk_size = static_cast<std::size_t>(bytes_read);
    const auto chunk_bytes = std::span{chunk}.first(chunk_size);
    buffer.insert(buffer.end(), chunk_bytes.begin(), chunk_bytes.end());
    return SocketReadStatus::bytes_read;
}

void dispatchCompleteFrames(std::vector<std::uint8_t>& buffer,
                            SessionId session_id,
                            const FrameHandler& frame_handler) {
    /* Extracts every complete length-prefixed frame currently in buffer.
     * Leaves any partial trailing bytes buffered for the next socket read. */
    while (buffer.size() >= frame_header_size) {
        // 1. Wait until the full length-prefixed frame has arrived
        const std::size_t frame_size =
            frame_header_size + readBodyLength(buffer[0], buffer[1]);
        if (buffer.size() < frame_size) {
            return;
        }

        // 2. Move the complete frame out and deliver it with its SessionId
        const auto frame_end =
            buffer.begin() +
            static_cast<Frame::difference_type>(frame_size);
        Frame frame{buffer.begin(), frame_end};
        buffer.erase(buffer.begin(), frame_end);
        frame_handler(session_id, std::move(frame));
    }
}

}  // namespace stock_exchange::gateway

#include <stock_exchange/gateway/gateway.hpp>

#include <array>
#include <cerrno>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

#include <sys/epoll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <stock_exchange/gateway/frame_reader.hpp>
#include <stock_exchange/gateway/socket_utils.hpp>

namespace stock_exchange::gateway {
namespace {

constexpr std::uint32_t read_events = EPOLLIN | EPOLLRDHUP;
constexpr std::uint32_t read_write_events = EPOLLIN | EPOLLOUT | EPOLLRDHUP;

}  // namespace

class Gateway::ClientConnection {
public:
    ClientConnection(OwnedSocket socket, SessionId session_id)
        : socket_(std::move(socket)), session_id_(session_id) {
        /* Stores the socket, routing SessionId, and read/write buffers for one client. */
    }

    OwnedSocket socket_;
    SessionId session_id_;
    std::vector<std::uint8_t> read_buffer_;
    std::vector<std::uint8_t> write_buffer_;
    bool watching_write_{false};
};

Gateway::Gateway(GatewayConfig config) : config_(std::move(config)) {
    /* Creates a stopped Gateway with the given listener configuration. */
}

Gateway::~Gateway() {
    /* Closes all client sockets, epoll descriptor, and listener socket. */
    close();
}

std::expected<void, GatewayError> Gateway::start() {
    /* Resolves the bind address, opens the listener socket, and enables epoll.
     * Returns an error if already started, misconfigured, or any OS call fails. */

    // 1. Reject double starts and non-positive listen backlogs
    if (listening_socket_ != invalid_socket ||
        epoll_descriptor_ != invalid_socket) {
        return std::unexpected(makeSocketError("start", EALREADY));
    }
    if (config_.listen_backlog <= 0) {
        return std::unexpected(
            makeError("listen", EINVAL, "listen backlog must be positive"));
    }

    // 2. Resolve bind addresses and create the listening socket
    auto addresses_result = resolveBindAddresses(config_);
    if (!addresses_result.has_value()) {
        return std::unexpected(addresses_result.error());
    }

    auto listener_result =
        createListeningSocket(*addresses_result, config_.listen_backlog);
    if (!listener_result.has_value()) {
        return std::unexpected(listener_result.error());
    }

    // 3. Register the listener socket with epoll
    auto epoll_result = registerListenerWithEpoll(listener_result->get());
    if (!epoll_result.has_value()) {
        return std::unexpected(epoll_result.error());
    }

    // 4. Commit ownership only after every setup step succeeds
    listening_socket_ = listener_result->release();
    epoll_descriptor_ = epoll_result->release();
    return {};
}

std::expected<std::uint16_t, GatewayError> Gateway::listeningPort() const {
    /* Queries the OS for the TCP port bound to the active listening socket. */
    if (listening_socket_ == invalid_socket) {
        return std::unexpected(makeSocketError("getsockname", ENOTCONN));
    }

    sockaddr_storage socket_address{};
    socklen_t socket_address_length = sizeof(socket_address);
    if (getsockname(listening_socket_,
                    reinterpret_cast<sockaddr*>(&socket_address),
                    &socket_address_length) != 0) {
        return std::unexpected(makeSocketError("getsockname", errno));
    }
    return extractPortFromAddress(socket_address);
}

void Gateway::setDisconnectHandler(DisconnectHandler disconnect_handler) {
    /* Registers a callback fired whenever a client session is closed or dropped. */
    disconnect_handler_ = std::move(disconnect_handler);
}

// --- Inbound flow ---

std::optional<GatewayError> Gateway::validateProcessRequest(
    std::chrono::milliseconds timeout,
    const FrameHandler& frame_handler) const {
    /* Checks gateway state, frame callback, and timeout before epoll_wait. */
    if (listening_socket_ == invalid_socket ||
        epoll_descriptor_ == invalid_socket) {
        return makeSocketError("accept", ENOTCONN);
    }
    if (!frame_handler) {
        return makeSocketError("process", EINVAL);
    }
    if (timeout.count() < 0 ||
        timeout.count() > std::numeric_limits<int>::max()) {
        return makeSocketError("epoll_wait", EINVAL);
    }
    return std::nullopt;
}

std::expected<bool, GatewayError> Gateway::dispatchEvent(
    int event_fd, std::uint32_t events, const FrameHandler& frame_handler) {
    /* Routes one ready epoll event to either client accept or socket I/O. */
    if (event_fd == listening_socket_) {
        return acceptClient();
    }
    return handleClientEvent(event_fd, events, frame_handler);
}

std::expected<bool, GatewayError> Gateway::processEvents(
    std::chrono::milliseconds timeout, const FrameHandler& frame_handler) {
    /* Waits up to timeout for epoll activity and dispatches ready sockets.
     * Returns true if at least one event was handled, or false on timeout. */

    // 1. Validate gateway state, callback, and timeout bounds
    if (const auto error = validateProcessRequest(timeout, frame_handler)) {
        return std::unexpected(*error);
    }

    // 2. Wait for ready descriptors from epoll
    constexpr int max_events = 16;
    std::array<epoll_event, max_events> events{};
    const int event_count = epoll_wait(epoll_descriptor_, events.data(),
                                       max_events,
                                       static_cast<int>(timeout.count()));
    if (event_count == 0) {
        return false;
    }
    if (event_count == -1) {
        if (errno == EINTR) {
            return false;
        }
        return std::unexpected(makeSocketError("epoll_wait", errno));
    }

    // 3. Dispatch each ready accept or client read/write event
    bool handled_event = false;
    for (int event_index = 0; event_index < event_count; ++event_index) {
        const auto result =
            dispatchEvent(events[event_index].data.fd,
                          events[event_index].events, frame_handler);
        if (!result.has_value()) {
            return std::unexpected(result.error());
        }
        if (result.value()) {
            handled_event = true;
        }
    }
    return handled_event;
}

std::expected<void, GatewayError> Gateway::addClientConnection(int client_fd) {
    /* Wraps an accepted socket with a new SessionId and registers it with epoll. */
    OwnedSocket accepted_socket{client_fd};
    if (next_session_id_ == 0) {
        return std::unexpected(makeSocketError("accept", EOVERFLOW));
    }
    if (const auto result =
            registerSocketWithEpoll(epoll_descriptor_, client_fd, read_events);
        !result.has_value()) {
        return std::unexpected(result.error());
    }

    const SessionId session_id = next_session_id_;
    auto connection = std::make_unique<ClientConnection>(
        std::move(accepted_socket), session_id);
    const bool inserted =
        client_connections_.emplace(client_fd, std::move(connection)).second;
    if (!inserted) {
        return std::unexpected(makeSocketError("epoll_ctl", EEXIST));
    }
    session_to_fd_.emplace(session_id, client_fd);
    ++next_session_id_;
    return {};
}

void Gateway::removeClientConnection(int client_fd) {
    /* Drops a client connection from both maps and notifies disconnect_handler_. */
    const auto it = client_connections_.find(client_fd);
    if (it == client_connections_.end()) {
        return;
    }
    const SessionId session_id = it->second->session_id_;
    session_to_fd_.erase(session_id);
    client_connections_.erase(it);
    if (disconnect_handler_) {
        disconnect_handler_(session_id);
    }
}

std::expected<bool, GatewayError> Gateway::acceptClient() {
    /* Accepts one incoming TCP client and adds it to active connections. */
    const auto client_result = acceptNonBlockingSocket(listening_socket_);
    if (!client_result.has_value()) {
        return std::unexpected(client_result.error());
    }
    if (client_result.value() == invalid_socket) {
        return false;
    }
    if (const auto added = addClientConnection(client_result.value());
        !added.has_value()) {
        return std::unexpected(added.error());
    }
    return true;
}

bool Gateway::deliverBufferedFrames(int client_fd,
                                    SessionId session_id,
                                    const FrameHandler& frame_handler) {
    /* Extracts complete frames safely even if frame_handler closes this session.
     * Returns false if the connection was closed while handling a frame. */
    const auto it = client_connections_.find(client_fd);
    if (it == client_connections_.end()) {
        return false;
    }

    // Collect complete frames before invoking callbacks so erasing this connection is safe.
    std::vector<Frame> ready_frames;
    dispatchCompleteFrames(it->second->read_buffer_, session_id,
                           [&ready_frames](SessionId, Frame frame) {
                               ready_frames.push_back(std::move(frame));
                           });

    for (Frame& frame : ready_frames) {
        frame_handler(session_id, std::move(frame));
        if (!client_connections_.contains(client_fd)) {
            return false;
        }
    }
    return true;
}

std::expected<bool, GatewayError> Gateway::handleClientEvent(
    int client_fd, std::uint32_t events, const FrameHandler& frame_handler) {
    /* Drains pending writes and incoming bytes for one client connection.
     * Removes the connection on peer close, slow-client overflow, or socket error. */

    // 1. Drain any buffered outbound bytes first when socket is writable
    if ((events & EPOLLOUT) != 0) {
        const auto it = client_connections_.find(client_fd);
        if (it == client_connections_.end()) {
            return false;
        }
        if (!flushWriteBuffer(client_fd, *it->second)) {
            return true;
        }
    }

    // 2. Skip reads if only EPOLLOUT fired and no disconnect/read flag is set
    if ((events & (EPOLLIN | EPOLLRDHUP | EPOLLHUP | EPOLLERR)) == 0) {
        return true;
    }

    // 3. Keep reading until the socket would block, closes, or fails
    while (true) {
        const auto connection_entry = client_connections_.find(client_fd);
        if (connection_entry == client_connections_.end()) {
            return true;
        }
        auto& connection = *connection_entry->second;
        const SessionId session_id = connection.session_id_;
        const auto read_result =
            readAvailableBytes(client_fd, connection.read_buffer_);
        if (!read_result.has_value()) {
            removeClientConnection(client_fd);
            return std::unexpected(read_result.error());
        }

        if (read_result.value() == SocketReadStatus::bytes_read) {
            if (!deliverBufferedFrames(client_fd, session_id, frame_handler)) {
                return true;
            }
            continue;
        }
        if (read_result.value() == SocketReadStatus::peer_closed ||
            hasDisconnectEvent(events)) {
            removeClientConnection(client_fd);
        }
        return true;
    }
}

// --- Outbound flow ---

bool Gateway::flushWriteBuffer(int client_fd, ClientConnection& connection) {
    /* Sends queued outbound bytes non-blockingly and toggles EPOLLOUT as needed.
     * Drops the connection and returns false on socket error. */
    std::size_t sent_total = 0;
    while (sent_total < connection.write_buffer_.size()) {
        const ssize_t sent = ::send(
            client_fd, connection.write_buffer_.data() + sent_total,
            connection.write_buffer_.size() - sent_total, MSG_NOSIGNAL);
        if (sent > 0) {
            sent_total += static_cast<std::size_t>(sent);
            continue;
        }
        if (sent == -1 && errno == EINTR) {
            continue;
        }
        if (sent == -1 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            break;
        }
        removeClientConnection(client_fd);
        return false;
    }

    if (sent_total > 0) {
        connection.write_buffer_.erase(
            connection.write_buffer_.begin(),
            connection.write_buffer_.begin() +
                static_cast<Frame::difference_type>(sent_total));
    }

    const bool need_write = !connection.write_buffer_.empty();
    if (need_write != connection.watching_write_) {
        const std::uint32_t mask = need_write ? read_write_events : read_events;
        if (!modifySocketEpollEvents(epoll_descriptor_, client_fd, mask)
                 .has_value()) {
            removeClientConnection(client_fd);
            return false;
        }
        connection.watching_write_ = need_write;
    }
    return true;
}

bool Gateway::sendFrame(SessionId session_id,
                        std::span<const std::uint8_t> frame) {
    /* Buffers and flushes one response frame; disconnects slow overflowing clients. */
    const auto fd_it = session_to_fd_.find(session_id);
    if (fd_it == session_to_fd_.end()) {
        return false;
    }
    const int client_fd = fd_it->second;
    const auto conn_it = client_connections_.find(client_fd);
    if (conn_it == client_connections_.end()) {
        session_to_fd_.erase(fd_it);
        return false;
    }

    auto& connection = *conn_it->second;
    if (connection.write_buffer_.size() + frame.size() >
        config_.max_write_buffer_bytes) {
        removeClientConnection(client_fd);
        return false;
    }

    connection.write_buffer_.insert(connection.write_buffer_.end(),
                                    frame.begin(), frame.end());
    return flushWriteBuffer(client_fd, connection);
}

void Gateway::closeSession(SessionId session_id) {
    /* Closes and removes the client socket associated with session_id. */
    const auto fd_it = session_to_fd_.find(session_id);
    if (fd_it == session_to_fd_.end()) {
        return;
    }
    removeClientConnection(fd_it->second);
}

void Gateway::close() noexcept {
    /* Closes every active client connection, epoll descriptor, and listener. */
    session_to_fd_.clear();
    client_connections_.clear();

    if (epoll_descriptor_ != invalid_socket) {
        ::close(epoll_descriptor_);
        epoll_descriptor_ = invalid_socket;
    }
    if (listening_socket_ != invalid_socket) {
        ::close(listening_socket_);
        listening_socket_ = invalid_socket;
    }
}

}  // namespace stock_exchange::gateway

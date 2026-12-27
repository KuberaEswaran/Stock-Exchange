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

class Gateway::ClientConnection {
public:
    ClientConnection(OwnedSocket socket, SessionId session_id)
        : socket_(std::move(socket)), session_id_(session_id) {
        /* Stores the socket, routing SessionId, and read buffer for one client. */
    }

    OwnedSocket socket_;
    SessionId session_id_;
    std::vector<std::uint8_t> read_buffer_;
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
    /* Queries the OS for the TCP port bound to the active listening socket.
     * Returns the port in host byte order. */

    // 1. Ensure the listener socket is active
    if (listening_socket_ == invalid_socket) {
        return std::unexpected(makeSocketError("getsockname", ENOTCONN));
    }

    // 2. Read the bound socket address from the kernel
    sockaddr_storage socket_address{};
    socklen_t socket_address_length = sizeof(socket_address);
    if (getsockname(listening_socket_,
                    reinterpret_cast<sockaddr*>(&socket_address),
                    &socket_address_length) != 0) {
        return std::unexpected(makeSocketError("getsockname", errno));
    }

    // 3. Extract the host-order port for IPv4 or IPv6
    return extractPortFromAddress(socket_address);
}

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
    /* Routes one ready epoll event to either client accept or socket reading. */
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
        return std::unexpected(makeSocketError("epoll_wait", errno));
    }

    // 3. Dispatch each ready accept or client read event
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
    /* Wraps an accepted socket with a new SessionId and registers it with epoll.
     * Closes the socket automatically if session IDs overflow or registration fails. */

    // 1. Take ownership and ensure session IDs have not wrapped
    OwnedSocket accepted_socket{client_fd};
    if (next_session_id_ == 0) {
        return std::unexpected(makeSocketError("accept", EOVERFLOW));
    }

    // 2. Register the client socket with epoll for reads and peer shutdown
    if (const auto result = registerSocketWithEpoll(
            epoll_descriptor_, client_fd, EPOLLIN | EPOLLRDHUP);
        !result.has_value()) {
        return std::unexpected(result.error());
    }

    // 3. Store the connection and advance the routing SessionId counter
    auto connection = std::make_unique<ClientConnection>(
        std::move(accepted_socket), next_session_id_);
    const bool inserted =
        client_connections_.emplace(client_fd, std::move(connection)).second;
    if (!inserted) {
        return std::unexpected(makeSocketError("epoll_ctl", EEXIST));
    }
    ++next_session_id_;
    return {};
}

std::expected<bool, GatewayError> Gateway::acceptClient() {
    /* Accepts one incoming TCP client and adds it to active connections.
     * Returns false if the readiness event went stale and no client waited. */

    // 1. Accept one non-blocking client socket
    const auto client_result = acceptNonBlockingSocket(listening_socket_);
    if (!client_result.has_value()) {
        return std::unexpected(client_result.error());
    }
    if (client_result.value() == invalid_socket) {
        return false;
    }

    // 2. Track the accepted client under a new SessionId
    if (const auto added = addClientConnection(client_result.value());
        !added.has_value()) {
        return std::unexpected(added.error());
    }
    return true;
}

std::expected<bool, GatewayError> Gateway::handleClientEvent(
    int client_fd, std::uint32_t events, const FrameHandler& frame_handler) {
    /* Drains all readable bytes from one client and delivers complete frames.
     * Removes the connection when the peer closes or a socket error occurs. */

    // 1. Find the active connection record for this descriptor
    const auto connection_entry = client_connections_.find(client_fd);
    if (connection_entry == client_connections_.end()) {
        return false;
    }

    // 2. Keep reading until the socket would block, closes, or fails
    auto& connection = *connection_entry->second;
    while (true) {
        auto read_result =
            readAvailableBytes(client_fd, connection.read_buffer_);
        if (!read_result.has_value()) {
            client_connections_.erase(connection_entry);
            return std::unexpected(read_result.error());
        }

        if (read_result.value() == SocketReadStatus::bytes_read) {
            dispatchCompleteFrames(connection.read_buffer_,
                                   connection.session_id_, frame_handler);
            continue;
        }
        if (read_result.value() == SocketReadStatus::peer_closed ||
            hasDisconnectEvent(events)) {
            client_connections_.erase(connection_entry);
        }
        return true;
    }
}

void Gateway::close() noexcept {
    /* Closes every active client connection, epoll descriptor, and listener.
     * Safe to call repeatedly without leaking or double-closing descriptors. */

    // 1. Drop client connections first so their sockets close cleanly
    client_connections_.clear();

    // 2. Close the epoll descriptor if open
    if (epoll_descriptor_ != invalid_socket) {
        ::close(epoll_descriptor_);
        epoll_descriptor_ = invalid_socket;
    }

    // 3. Close the listening socket if open
    if (listening_socket_ != invalid_socket) {
        ::close(listening_socket_);
        listening_socket_ = invalid_socket;
    }
}

}  // namespace stock_exchange::gateway

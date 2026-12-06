# TcpClient Refactor Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Refactor `TcpClient` into readable, testable connection, socket, I/O, and framing helpers while preserving its public API, synchronous behavior, and binary protocol.

**Architecture:** Keep `TcpClient` as the only public transport class. Keep the public header unchanged and place small private RAII/resource and platform-adapter helpers in `tcp_client.cpp`; the four public methods remain orchestration methods. Use one owned socket, one platform-neutral readiness/error interface, exact send/receive loops, and explicit frame-length validation.

**Tech Stack:** C++23, `std::expected`, GoogleTest, POSIX sockets on Linux, CMake.

**Spec:** User-provided `TcpClient` refactoring requirements in this request.

## Global Constraints

- Preserve the public API: `connect()`, `send()`, `receive()`, and `close()`.
- Preserve the existing TCP protocol, little-endian two-byte frame-length prefix, and synchronous communication.
- Do not add asynchronous networking, threads, epoll, io_uring, or unrelated architectural changes.
- Keep `matching_core` and other client modules untouched unless a compile/include adjustment is strictly required.
- Continue returning `std::expected` with the existing `TcpError` fields.
- Add a concise two-to-three-line comment to every new or materially changed helper function, explaining its responsibility and any non-obvious system behavior.
- Use RAII for socket ownership; `close()` must remain idempotent and the destructor must not double-close.

## File Structure

- **Modify:** `src/client/transport/tcp_client.cpp`
  - Keep platform headers and platform-specific syscall details in one private implementation section.
  - Add private socket ownership, address-list cleanup, readiness, error, exact-I/O, and framing helpers.
  - Keep `TcpClient::connect`, `send`, `receive`, and `close` as short orchestration methods.
- **Inspect, normally do not modify:** `include/stock_exchange/client/transport/tcp_client.hpp`
  - Preserve the existing public API and ownership-visible behavior.
  - Only change private member representation if the implementation requires it and the resulting header remains minimal.
- **Modify:** `tests/unit/client/transport/tcp_client_test.cpp`
  - Extend the existing local-server tests to cover chunked reads, malformed lengths, disconnects, repeated close, and connection failures.
  - Keep tests deterministic and platform-compatible.
- **Inspect, normally do not modify:** `include/stock_exchange/client/transport/tcp_error.hpp`, `include/stock_exchange/client/protocol/binary_frame_encoder.hpp`, `docs/protocol.md`, and `CMakeLists.txt`.
  - Confirm error shape, frame type, protocol limits, and existing target wiring before implementation.

## Proposed Private Structure

Use focused private functions/types rather than adding public classes:

```cpp
using SocketHandle = int;

class OwnedSocket;                 // closes exactly one valid handle
class AddressList;                 // frees getaddrinfo results

std::expected<AddressList, TcpError> resolveServerAddresses(...);
std::expected<OwnedSocket, TcpError> createConfiguredSocket(...);
std::expected<void, TcpError> establishConnection(...);
std::expected<void, TcpError> waitForConnection(...);
std::expected<void, TcpError> verifyConnection(...);
std::expected<void, TcpError> writeAll(...);
std::expected<void, TcpError> readExactly(...);
std::expected<std::size_t, TcpError> readFrameLength(...);
std::expected<BinaryFrame, TcpError> readFrame(...);
```

The exact representation may use move-only helpers and custom deleters rather than these exact class names, but each helper must retain one responsibility. Private helpers expose shared operations such as `lastSocketError`, `isInterrupted`, `isConnectionPending`, `setBlockingMode`, `closeSocket`, and `socketErrorMessage`.

### Task 1: Capture the current transport behavior in focused tests

**Files:**
- Modify: `tests/unit/client/transport/tcp_client_test.cpp`
- Inspect: `include/stock_exchange/client/transport/tcp_client.hpp`
- Inspect: `include/stock_exchange/client/transport/tcp_error.hpp`

**Interfaces:**
- Consumes: Existing `TcpClient` API and `TcpError`.
- Produces: Deterministic regression coverage for the behavior the refactor must preserve.

- [ ] **Step 1: Add a local test-server receive loop**

Update `LocalEchoServer` so it reads the request until all three bytes arrive instead of assuming one `recv` returns the complete request. Keep the response frame `{3, 0, 9, 8, 7}` and make the server send it in at least two writes, proving the client handles a split TCP stream.

- [ ] **Step 2: Add disconnect and framing tests**

Add one-behavior-per-test cases named with the repository convention:

```cpp
TEST(TcpClientTest, ReceiveWhenPeerDisconnectsReturnsReceiveError);
TEST(TcpClientTest, ReceiveWithZeroLengthFrameReturnsReceiveError);
TEST(TcpClientTest, CloseCanBeCalledRepeatedlyWithoutAffectingNextConnection);
```

The disconnect server must close after accepting without sending a frame. The zero-length server must send `{0, 0}`. Assert `has_value()` is false and `error().operation == "receive"` for receive failures.

- [ ] **Step 3: Run the focused tests before implementation**

Run:

```text
cmake --build build --target tcp_client_test
ctest --test-dir build -R TcpClientTest --output-on-failure
```

Expected: existing tests pass; the newly added malformed/disconnect assertions may fail against the current implementation, documenting the behavior the refactor must implement.

- [ ] **Step 4: Commit the test baseline**

```text
git add tests/unit/client/transport/tcp_client_test.cpp
git commit -m "test: define TcpClient transport edge cases"
```

### Task 2: Isolate platform socket operations and add RAII ownership

**Files:**
- Modify: `src/client/transport/tcp_client.cpp`
- Inspect: `include/stock_exchange/client/transport/tcp_client.hpp`

**Interfaces:**
- Consumes: Existing `TcpClientConfig`, `TcpError`, and platform socket APIs.
- Produces: Private move-only socket/address ownership and platform-neutral helpers used by later tasks.

- [ ] **Step 1: Define named protocol and socket constants**

Add private constants for the frame header size (`2`), maximum encoded frame length (`std::numeric_limits<std::uint16_t>::max()`), and the invalid internal socket state. Use these constants in all framing and state checks instead of repeated literals.

- [ ] **Step 2: Encapsulate platform-specific operations**

Keep Linux/POSIX operations in direct or small private functions for:

```cpp
lastSocketError();
socketErrorMessage(int);
isInterrupted(int);
isConnectionPending(int);
setBlockingMode(SocketHandle, bool);
closeSocket(SocketHandle);
```

Check every return value from `fcntl`, `select`, `connect`, `getsockopt`, and socket option calls. Convert failures into `TcpError` with the correct operation name rather than silently continuing.

- [ ] **Step 3: Add move-only socket ownership**

Implement a private `OwnedSocket` (or equivalent custom-deleter holder) that closes only valid handles, transfers ownership on move, releases on successful assignment to `TcpClient`, and supports idempotent reset. Ensure failed address attempts close their candidate before trying the next address.

- [ ] **Step 4: Add address-list ownership**

Wrap the `addrinfo*` returned by `getaddrinfo` so every return path calls `freeaddrinfo`, including lookup failure after partial setup and all candidate-connection failures.

- [ ] **Step 5: Build the transport target**

Run:

```text
cmake --build build --target client_request tcp_client_test
```

Expected: compilation succeeds with no public API changes and no ownership warnings/errors.

- [ ] **Step 6: Commit the resource/platform boundary**

```text
git add src/client/transport/tcp_client.cpp
git commit -m "refactor: isolate TcpClient socket ownership"
```

### Task 3: Refactor connection establishment into an explicit workflow

**Files:**
- Modify: `src/client/transport/tcp_client.cpp`
- Modify: `tests/unit/client/transport/tcp_client_test.cpp`

**Interfaces:**
- Consumes: Platform-neutral socket helpers and RAII ownership from Task 2.
- Produces: A `connect()` implementation organized as reset, resolve, candidate creation, non-blocking connect, readiness wait, verification, blocking restoration, and ownership transfer.

- [ ] **Step 1: Add connection helper comments and signatures**

Document each helper in two or three lines immediately above its definition. The comments must explain the operation, inputs/outputs, and the non-obvious fact that a non-blocking `connect` completes only after write readiness plus `SO_ERROR` verification.

- [ ] **Step 2: Implement address resolution**

Create `resolveServerAddresses` using `AF_UNSPEC`, `SOCK_STREAM`, `IPPROTO_TCP`, and the configured host/port. Return a `TcpError` using `gai_strerror`.

- [ ] **Step 3: Implement candidate socket creation/configuration**

Create a candidate socket for each address, check socket creation, set non-blocking mode before `connect`, and stop processing that candidate when configuration fails. Do not retain a candidate until it has been fully verified.

- [ ] **Step 4: Implement readiness and verification**

Use `select` with the configured timeout. Distinguish:

```text
immediate connect success
connection pending followed by readiness and SO_ERROR == 0
timeout from select
interrupted system calls (retry where safe)
connection refusal/failure from SO_ERROR
```

Restore blocking mode only after successful verification, check that restoration call, then move the owned socket into `TcpClient`.

- [ ] **Step 5: Make `connect()` the orchestrator**

The public method should read as:

```cpp
close();
resolve addresses;
for each address:
    create/configure candidate;
    establish and verify candidate;
    if successful, adopt candidate and return {};
return the last meaningful connection error;
```

Add a two-to-three-line comment above `TcpClient::connect` describing this workflow, not socket syscall details.

- [ ] **Step 6: Add timeout and failed-candidate assertions**

Retain `ConnectToUnavailablePortReturnsError` and, where platform behavior permits, assert that a short timeout produces an error without leaving the client connected. Do not assert a platform-specific numeric errno in cross-platform tests; assert operation and `has_value()`.

- [ ] **Step 7: Build and run connection tests**

Run:

```text
cmake --build build --target tcp_client_test
ctest --test-dir build -R TcpClientTest.ConnectToUnavailablePortReturnsError --output-on-failure
ctest --test-dir build -R TcpClientTest.ConnectSendReceiveAndCloseUsesLocalServer --output-on-failure
```

Expected: unavailable-port and local-server connection tests pass on the target platform.

- [ ] **Step 8: Commit the connection workflow**

```text
git add src/client/transport/tcp_client.cpp tests/unit/client/transport/tcp_client_test.cpp
git commit -m "refactor: separate TcpClient connection establishment"
```

### Task 4: Separate exact transmission from frame reception

**Files:**
- Modify: `src/client/transport/tcp_client.cpp`
- Modify: `tests/unit/client/transport/tcp_client_test.cpp`

**Interfaces:**
- Consumes: Established socket state and platform-neutral error helpers.
- Produces: `writeAll`, `readExactly`, `readFrameLength`, and `readFrame` helpers used by the public `send()` and `receive()` methods.

- [ ] **Step 1: Implement connection-state validation**

Add one helper that returns `TcpError{"send", ...}` or `TcpError{"receive", ...}` for an invalid socket. Keep state validation out of byte-transfer loops.

- [ ] **Step 2: Implement `writeAll`**

Loop until the complete `BinaryFrame` has been sent. Handle positive partial writes, retry interrupted calls, and convert zero/negative results into a send error. Bound each syscall length by the platform API’s integer parameter range before casting from `std::size_t`.

- [ ] **Step 3: Implement `readExactly`**

Read exactly the requested number of bytes, handling partial reads and interrupted calls. Treat `recv == 0` as a graceful peer disconnect and return an explicit receive error rather than consulting stale `errno` state.

- [ ] **Step 4: Implement frame-header decoding and validation**

Read the two-byte little-endian length prefix into a named header buffer. Reject a zero length before allocating. Validate the decoded length against the named `std::uint16_t` protocol maximum before allocating `BinaryFrame`, then allocate exactly `header_size + payload_length` bytes.

- [ ] **Step 5: Make `send()` and `receive()` orchestrators**

The public methods should be readable as:

```cpp
validate connection;
writeAll(frame);
```

and:

```cpp
validate connection;
readFrameLength();
readFramePayload();
return complete frame;
```

Add two-to-three-line comments above each changed public method and each helper, emphasizing responsibility and partial-I/O behavior.

- [ ] **Step 6: Add chunked and disconnect coverage**

Update the local server to send the response header and payload in separate writes. Add a server that sends only a partial header or partial payload and closes; assert `receive()` returns an error and does not return a truncated frame.

- [ ] **Step 7: Build and run focused transport tests**

Run:

```text
cmake --build build --target tcp_client_test
ctest --test-dir build -R TcpClientTest --output-on-failure
```

Expected: all transport tests pass, including pre-connect errors, chunked response handling, malformed length rejection, graceful disconnect handling, and idempotent close.

- [ ] **Step 8: Commit the I/O and framing split**

```text
git add src/client/transport/tcp_client.cpp tests/unit/client/transport/tcp_client_test.cpp
git commit -m "refactor: separate TcpClient I/O and frame parsing"
```

### Task 5: Final verification and scope review

**Files:**
- Inspect: `src/client/transport/tcp_client.cpp`
- Inspect: `include/stock_exchange/client/transport/tcp_client.hpp`
- Inspect: `tests/unit/client/transport/tcp_client_test.cpp`
- Inspect: `CMakeLists.txt`

**Interfaces:**
- Consumes: Completed transport refactor.
- Produces: Build/test evidence and confirmation that no unrelated files were changed.

- [ ] **Step 1: Review the public-method reading order**

Confirm that reading `TcpClient::connect`, `TcpClient::send`, `TcpClient::receive`, and `TcpClient::close` reveals the complete high-level flow without requiring platform branches or framing details.

- [ ] **Step 2: Check error paths and ownership**

Verify every candidate socket, address list, and accepted client resource has one owner and one cleanup path. Verify all syscall return values touched by the refactor are checked, interrupted calls are handled intentionally, and peer disconnects do not use stale system-error values.

- [ ] **Step 3: Run the complete build and test suite**

Run:

```text
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

Expected: configure, build, and all discovered GoogleTests pass.

- [ ] **Step 4: Inspect the final diff**

Run:

```text
git diff --check
git status --short
git diff -- src/client/transport/tcp_client.cpp include/stock_exchange/client/transport/tcp_client.hpp tests/unit/client/transport/tcp_client_test.cpp
```

Confirm only the requested transport implementation and its tests were changed by this refactor; do not revert unrelated pre-existing worktree changes.

- [ ] **Step 5: Commit the verified refactor**

```text
git add src/client/transport/tcp_client.cpp include/stock_exchange/client/transport/tcp_client.hpp tests/unit/client/transport/tcp_client_test.cpp
git commit -m "refactor: improve TcpClient structure and error handling"
```

## Requirement Coverage Review

- God-method reduction: Tasks 2–4 split resolution, socket setup, readiness, verification, exact I/O, and framing.
- Separation of concerns: Task 4 isolates connection validation, byte transfer, and frame processing.
- Linux/POSIX isolation: Task 2 confines socket operations to private transport helpers.
- Error handling: Tasks 2–4 cover setup failures, timeout, interruption, refusal, graceful disconnect, malformed length, and socket errors.
- Resource safety: Task 2 introduces address-list and socket RAII; Tasks 3–5 verify failure-path cleanup.
- Magic values: Task 2 names header and protocol limits.
- Partial I/O: Task 4 adds chunked read/write behavior.
- Public API and protocol compatibility: all tasks preserve the existing header API and two-byte little-endian frame format.
- Build and tests: Task 5 runs the repository’s CMake/CTest workflow.


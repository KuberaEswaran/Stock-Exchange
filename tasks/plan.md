# Implementation Plan: Client Package Structure and Simple TCP Client

## Goal

Build the client flow in a straight line with small, easy-to-find
responsibilities, while keeping `client_main.cpp` limited to application
composition and startup:

```text
main()
    -> construct dependencies
    -> ClientOrderPipeline::run()
        -> getInput()
        -> OrderRequest
        -> encode()
        -> BinaryFrame
    -> future transport/response stages
```

The refactor must preserve the current observable behavior: one input order is
read, one binary frame is produced, and the executable exits successfully.
Only implement the next step when the previous step is tested and working.

## Current Violation

`src/client/client_main.cpp` currently owns both dependency construction and
the input-to-binary processing sequence. That makes the entry point responsible
for application behavior and makes the sequence harder to test without running
the executable.

## Safe Refactor Boundary

Add a `ClientOrderPipeline` application-service class under the client module.
It receives an `OrderInputReader` and `BinaryFrameEncoder` by reference and
exposes one `run()` operation that returns the encoded `BinaryFrame`.

- **Choice:** use a small concrete pipeline instead of interfaces, factories,
  or a generic dependency-injection framework.
- **Reason:** the current flow has two concrete collaborators and no alternate
  implementations; references are sufficient for deterministic unit tests.
- **Trade-off:** the pipeline is coupled to these concrete types, but avoids
  premature abstraction and keeps the refactor easy to reverse.

`main()` remains responsible only for process-level wiring:

1. Construct standard-stream dependencies.
2. Construct the pipeline.
3. Invoke `run()`.
4. Preserve the current exit behavior.

The pipeline must not own streams, perform network I/O, print additional
messages, or change request/frame formats.

## Client Package Structure

The current `client` directory mixes application orchestration, CLI input,
wire encoding, and the future transport layer. This makes ownership
unclear as the client grows.

Use responsibility-based subdirectories while keeping the public include
namespace under `stock_exchange::client`:

```text
include/stock_exchange/client/
├── application/
│   └── client_order_pipeline.hpp
├── cli/
│   └── order_input_reader.hpp
├── protocol/
│   ├── binary_frame_encoder.hpp
│   └── order_request.hpp
└── transport/
    ├── tcp_client.hpp
    └── tcp_client_config.hpp

src/client/
├── application/
│   └── client_order_pipeline.cpp
├── cli/
│   └── order_input_reader.cpp
├── protocol/
│   ├── binary_frame_encoder.cpp
│   └── order_request.cpp
├── transport/
│   └── tcp_client.cpp
└── client_main.cpp

tests/unit/client/
├── application/
│   └── client_order_pipeline_test.cpp
├── cli/
│   └── order_input_reader_test.cpp
├── protocol/
│   ├── binary_frame_encoder_test.cpp
│   └── client_order_request_test.cpp
└── transport/
    └── tcp_client_test.cpp
```

- **Choice:** group files by responsibility, not by implementation file type.
- **Reason:** CLI, protocol, application, and transport have different
  change reasons and test seams.
- **Trade-off:** moving files creates a temporary CMake/include diff, but
  prevents the client root from becoming a miscellaneous catch-all.

The initial move must be behavior-preserving. Update CMake source lists,
include directives, and test registration in the same change. Do not combine
the move with TCP behavior changes.

## Responsibilities and Names

### `OrderRequest`

A data-only type. It stores:

- `side`
- `symbol`
- `price`
- `quantity`
- `client_order_id`

It does not read input, encode bytes, connect to TCP, or print responses.

### `OrderInputReader`

Function:

```cpp
OrderRequest getInput();
```

Responsibility: read one terminal order and create an `OrderRequest`.

### `BinaryFrameEncoder`

Function:

```cpp
BinaryFrame convertToBinary(const OrderRequest& request);
```

Responsibility: convert one valid request to binary. It does not read terminal
input or use sockets.

### `TcpClient`

Functions:

```cpp
std::expected<void, TcpError> connect();
std::expected<void, TcpError> send(const BinaryFrame& request);
std::expected<BinaryFrame, TcpError> receive();
void close();
```

Responsibility: TCP communication only.

The class owns one socket using RAII. `close()` is safe to call more than once,
and the destructor closes any remaining socket. No separate socket manager,
connection wrapper, factory, or transport interface is needed.

### `TcpClientConfig`

Configuration passed into `TcpClient`:

- host: `127.0.0.1` by default
- port: `9000` by default
- connect timeout: explicit finite duration

The host and port remain constructor-configurable. `9000` is a development
default, not a server contract discovered in the repository.

### `TcpError`

An error value that preserves the POSIX error number and a readable operation
context. `TcpClient` returns `std::expected` and does not throw for expected
socket failures.

### `ResponsePrinter`

Function:

```cpp
void printResponse(const BinaryFrame& response);
```

Responsibility: display the server result in the terminal.

## Ordered Tasks

### Phase 1: Existing client foundations

### Task 1: Add `OrderInputReader::getInput` (Complete)

- Read one order from the terminal.
- Accept `buy` or `sell`.
- Create and return `OrderRequest`.
- Test valid buy, valid sell, and invalid side.

```cpp
OrderInputReader input_reader{std::cin};
OrderRequest request = input_reader.getInput();
```

### Task 2: Add `BinaryFrameEncoder::encode` (Complete)

- Accept an `OrderRequest`.
- Convert fields to the defined binary format.
- Test deterministic output.

### Checkpoint: Existing client foundations

- [x] Input-reader tests pass.
- [x] Binary-frame encoder tests pass.
- [x] Existing executable behavior is unchanged.

### Phase 2: Entry-point SRP refactor

### Task 3: Introduce `ClientOrderPipeline` (Complete)

- Add a public client header and implementation.
- Store references to `OrderInputReader` and `BinaryFrameEncoder`.
- Implement `run()` as `getInput()` followed by `encode()`.
- Return the resulting `BinaryFrame`.
- Do not add networking, response handling, retries, or output beyond the
  reader's existing prompt.

**Acceptance criteria:**

- [x] `ClientOrderPipeline::run()` returns the same frame that direct reader
  plus encoder calls would produce.
- [x] The pipeline has no direct stream or socket ownership.
- [x] Existing reader and encoder APIs remain source-compatible.

**Verification:**

- [ ] Add a deterministic GoogleTest using string streams and the expected
  encoded frame.
- [ ] Build the client target and run the focused client tests.

**Dependencies:** Tasks 1 and 2.

**Files likely touched:**

- `include/stock_exchange/client/application/client_order_pipeline.hpp`
- `src/client/application/client_order_pipeline.cpp`
- `tests/unit/client/application/client_order_pipeline_test.cpp`
- `CMakeLists.txt`

**Estimated scope:** Medium: 4 files.

### Task 4: Make `main` a composition root (Complete)

- Construct the existing standard-stream reader and encoder.
- Construct `ClientOrderPipeline` with those collaborators.
- Invoke `run()` and retain the current discard/no-output behavior for the
  encoded frame.
- Remove the input and encoding sequence from `client_main.cpp`.

**Acceptance criteria:**

- [x] `client_main.cpp` only wires dependencies and starts the pipeline.
- [x] No business-flow sequencing remains in `main`.
- [x] The executable still accepts the same input and exits successfully.

**Verification:**

- [ ] Build `stock_exchange_client`.
- [ ] Run the executable with one valid order through standard input and verify
  it displays the existing prompt without changing the protocol output.
- [ ] Run the full configured CTest suite.

**Dependencies:** Task 3.

**Files likely touched:**

- `src/client/client_main.cpp`
- `CMakeLists.txt`

**Estimated scope:** Small: 2 files.

### Checkpoint: Entry-point refactor

- [x] Pipeline test passes.
- [x] Client executable builds.
- [x] Full CTest suite passes.
- [x] Refactor diff introduces no unrelated matching-core or protocol changes.

### Phase 3: Client package reorganization

### Task 5: Move client files into responsibility packages (Complete)

- Move existing application, input, and protocol files to the planned
  subdirectories.
- Update include paths and CMake source/test lists.
- Preserve the public namespace and all current behavior.
- Do not add transport implementation in this task.

**Acceptance criteria:**

- [x] No production source/header file remains directly under the client
  package root except `client_main.cpp`.
- [x] Existing includes and CMake targets resolve after the move.
- [x] No binary frame, input parsing, or pipeline behavior changes.

**Verification:**

- [x] Configure and build with CMake.
- [x] Run the full CTest suite.
- [x] Run the client executable with one valid order.

**Dependencies:** Tasks 1-4.

**Files likely touched:** Existing client headers, sources, tests, and
`CMakeLists.txt`.

**Estimated scope:** Large: 10+ file moves, no logic changes.

### Checkpoint: Client package reorganization

- [x] Client tree matches the documented structure.
- [x] Full CTest suite passes.
- [x] `git diff --stat` shows moves rather than duplicated files.

### Phase 4: TCP client foundation

### Task 6: Add simple TCP client types (Complete)

- Add `TcpClientConfig` with host, port, and finite timeout.
- Add a small `TcpError` value carrying operation context and `errno`.
- Add the `TcpClient` public interface with `connect`, `send`, `receive`, and
  `close`.
- Keep defaults `127.0.0.1` and `9000`.

**Acceptance criteria:**

- [x] Configuration can override host, port, and timeout.
- [x] `TcpError` preserves the failed operation and system error.
- [x] `TcpClient` owns the connection lifecycle and exposes no raw socket to
  callers.

**Verification:**

- [x] Unit-test default and custom configuration.
- [x] Unit-test error construction and error-number preservation.
- [x] Compile a client using the public TCP interface.

**Dependencies:** Task 5.

**Files likely touched:**

- `include/stock_exchange/client/transport/tcp_client.hpp`
- `include/stock_exchange/client/transport/tcp_client_config.hpp`
- `include/stock_exchange/client/transport/tcp_error.hpp`
- `tests/unit/client/transport/tcp_client_test.cpp`

**Estimated scope:** Medium: 4 files.

### Task 7: Implement connection and lifecycle (Complete)

- Create a POSIX TCP socket.
- Resolve the configured host and port.
- Establish the connection with a finite timeout.
- Store the connected socket inside `TcpClient`.
- Return `std::expected<void, TcpError>`.
- Close the socket on failed connection, explicit `close()`, and destruction.

**Acceptance criteria:**

- [x] Successful connection returns an engaged `std::expected`.
- [x] Unavailable endpoint returns a `TcpError` without indefinite blocking.
- [x] Socket ownership is released on failure and destruction.
- [x] POSIX/Linux/WSL2 behavior is implemented directly.

**Verification:**

- [x] Integration-test against a local test server.
- [x] Test unavailable port failure.
- [x] Test timeout behavior with a controlled endpoint.
- [x] Test explicit close and repeated close.
- [x] Run under the repository's normal CTest command.

**Dependencies:** Task 6.

**Estimated scope:** Large: 5-8 files.

### Task 8: Implement communication methods (Complete)

- Implement `send(const BinaryFrame&)`.
- Implement `receive()`.
- Preserve complete frame bytes and handle partial socket operations.
- Return `TcpError` when called before connection or when I/O fails.

**Acceptance criteria:**

- [x] A connected client can send a complete binary frame.
- [x] A connected client can receive the server's response bytes.
- [x] Partial send/receive operations do not lose or reorder bytes.
- [x] Calls on a closed or never-connected client return explicit errors.

**Verification:**

- [x] Use a local test server that receives and echoes a frame.
- [x] Test send/receive failure before connection.
- [x] Run the full CTest suite.

**Dependencies:** Task 7.

**Files likely touched:**

- `src/client/transport/tcp_client.cpp`
- `tests/unit/client/transport/tcp_client_test.cpp`

**Estimated scope:** Medium: 2 files.

### Task 9: Wire the client application

- Add `TcpClient` to the composition root.
- Keep input, encoding, transport, and presentation responsibilities separate.
- Do not add a response printer until the response format is defined.
- Preserve explicit close while relying on the destructor as a safety net.

**Acceptance criteria:**

- [ ] The application can create a configured client and connect.
- [ ] The application does not own raw socket details.
- [ ] Existing input and encoding tests remain unchanged.

**Verification:**

- [ ] Build the client executable.
- [ ] Run an end-to-end local client/server smoke test.
- [ ] Run the full CTest suite.

**Dependencies:** Tasks 8.

## Rules

- Follow SRP: one responsibility per class, with `main` limited to wiring.
- Follow KISS: no factories, interfaces, managers, or extra abstractions yet.
- Follow YAGNI: add only the class needed for the current step.
- Keep `OrderRequest` as data only.
- Keep client code independent from matching-engine internals.
- Do not implement server code until the client request path is complete.

## Out of Scope Until Later

- Server implementation.
- Matching and order-book insertion.
- Sequencing and journaling.
- Authentication and risk checks.
- Multiple order types.
- Reconnection and retry policies.

## Risks and Mitigations

| Risk | Impact | Mitigation |
|---|---|---|
| Pipeline becomes a second god object | High | Limit the first pipeline to input and encoding; define later transport stages separately. |
| Directory moves break includes or CMake | Medium | Make package moves a separate behavior-preserving task and run the full suite before transport work. |
| Non-blocking terminology conflicts with synchronous timeout | High | Treat the selected contract as synchronous timed connect; use a finite timeout and document that it does not block indefinitely. |
| POSIX APIs fail in the WSL2 build environment | High | Validate Linux headers and errno behavior directly in WSL2; do not add portability shims. |
| Port 9000 is assumed to have a running server | Medium | Keep the port configurable and use a local test server in integration tests. |
| TCP abstraction becomes over-engineered | Medium | Keep one `TcpClient`, one config struct, one error value, and four obvious operations. |
| Socket leaks on early return | High | Make ownership RAII-based and test explicit and destructor cleanup. |
| Refactor changes frame bytes | High | Reuse existing reader and encoder unchanged; compare pipeline output with the existing encoder test vector. |
| Tests only validate internals, not entry behavior | Medium | Build and run the executable with a valid standard-input order at the Phase 2 checkpoint. |
| Existing uncommitted client work is disrupted | Medium | Extend the existing plan and preserve current public APIs; do not rewrite completed tasks. |

## Open Questions

- What TCP endpoint configuration and response contract should be used before
  adding transport stages?
- Should future pipeline stages return a result or report through a printer?
  Defer this decision until the server response format exists.

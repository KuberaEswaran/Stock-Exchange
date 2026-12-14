# Implementation Plan: Client Request and Backend Response Path

## Goal

Complete the client request path and then build the first backend response
path, with one clear responsibility per component:

```text
main()
    -> construct dependencies
    -> ClientApplication::run()
        -> ClientOrderPipeline::run()
            -> getInput()
            -> OrderRequest
            -> encode()
            -> BinaryFrame
        -> TcpClient::connect()
        -> TcpClient::send()
        -> future receive stage
```

The client preserves the existing input and encoding behavior, then sends the
encoded frame to the configured endpoint. Transport failures are reported.
The backend tasks below define and implement the first response path.

## Current Status and Backend Gap

The client request path is complete. `ClientApplication` coordinates the
input/encoding pipeline and `TcpClient`; `main()` constructs dependencies and
starts the application.

The backend server request path is not implemented yet. The order book and
version 1 protocol codecs exist, but the gateway, sequencer, journal, and
matching-engine command flow remain future work.

## Safe Refactor Boundary

`ClientOrderPipeline` receives an `OrderInputReader` and `BinaryFrameEncoder`
by reference and exposes one `run()` operation that returns the encoded
`BinaryFrame`. It remains limited to input and encoding.

Add a `ClientApplication` that coordinates the order pipeline and `TcpClient`.
It does not own streams or sockets. It propagates transport errors to `main`.

- **Choice:** keep workflow coordination in a small application class, separate
  from the input/encoding pipeline and TCP implementation.
- **Reason:** this keeps `main` as a composition root and gives each component a
  distinct responsibility.
- **Trade-off:** the extra class adds one layer, but makes the workflow
  independently testable without expanding either the pipeline or transport.

- **Choice:** use a small concrete pipeline instead of interfaces, factories,
  or a generic dependency-injection framework.
- **Reason:** the current flow has two concrete collaborators and no alternate
  implementations; references are sufficient for deterministic unit tests.
- **Trade-off:** the pipeline is coupled to these concrete types, but avoids
  premature abstraction and keeps the refactor easy to reverse.

`main()` remains responsible only for process-level wiring:

1. Construct standard-stream dependencies.
2. Construct the input/encoding pipeline and TCP client.
3. Construct and invoke `ClientApplication`.
4. Report failures and return the process status.

The pipeline must not own streams, perform network I/O, or change
request/frame formats. `TcpClient` owns socket operations. `ClientApplication`
does not add response presentation until the response format is defined.

## Client Package Structure

The current `client` directory mixes application orchestration, CLI input,
wire encoding, and the future transport layer. This makes ownership
unclear as the client grows.

Use responsibility-based subdirectories while keeping the public include
namespace under `stock_exchange::client`:

```text
include/stock_exchange/client/
├── application/
│   ├── client_application.hpp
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
│   ├── client_application.cpp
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
│   ├── client_application_test.cpp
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

- Keep `ClientOrderPipeline` focused on reading input and encoding a frame.
- Add `ClientApplication` to coordinate the order pipeline and `TcpClient`.
- Keep socket operations inside `TcpClient`.
- Let `main` construct dependencies, run the application, and report failures.
- Do not add a response printer until the response format is defined.
- Defer receiving until the response format is defined.

**Acceptance criteria:**

- [x] `ClientOrderPipeline` remains limited to input and encoding.
- [x] `ClientApplication` coordinates encoding, connection, and sending.
- [x] `TcpClient` remains the only component that owns socket details.
- [x] `main` is limited to construction, application startup, and exit status.
- [x] Existing input and encoding behavior remains unchanged.

**Verification:**

- [x] Build the client executable.
- [x] Test application send against a local test server.
- [x] Run the full CTest suite.

**Dependencies:** Tasks 8.

### Phase 5: Backend request/response path

```text
TCP gateway accepts connection and assigns SessionId
    -> TCP bytes
    -> assemble a complete frame
    -> protocol::decodeAddOrder()
        -> WireAddOrderRequest
    -> gateway adapter attaches SessionId and maps domain fields
        -> matching_core::AddOrderCommand
    -> Sequencer
    -> Journal
    -> MatchingEngine
    -> response value
    -> protocol::encodeAccepted() or protocol::encodeRejected()
    -> gateway sends response on the originating connection
```

### Task 10: Define the initial wire contract

**Plan:**

1. Compare the draft protocol with the current encoder, its golden test vector,
   and the matching-core domain types. Record every mismatch.
2. Resolve the symbol representation:

   - **Choice:** use a four-byte fixed ASCII ticker on the wire and map it to
     `SymbolId` downstream.
   - **Reason:** the client sends ticker text and should not need the server's
     numeric symbol registry.
   - **Trade-off:** downstream mapping needs a ticker lookup; the wire field
     is limited to four characters.

   The earlier client encoded a numeric `SymbolId`, while the draft described
   an eight-byte symbol field. The selected contract matches the updated
   client's four-byte ticker encoding.

3. Specify the AddOrder frame header and payload: length semantics, type,
   version, byte order, field order/size, and `client_msg_seq` behavior.
4. Specify the initial Accepted/Rejected response fields, including
   `ref_msg_seq` correlation and rejection codes.
5. Define how malformed frames differ from well-formed but semantically
   rejected orders, including connection handling and journal eligibility.
6. Add request/response byte examples to `docs/protocol.md` and compare the
   request example to the existing encoder test vector. Keep this task
   documentation-only; implement any codec/client changes in Task 11.

**Design note:** The request and response layouts, byte examples, message types,
and rejection codes are specified in [`protocol.md`](../docs/protocol.md).
Accepted responses are intentionally empty beyond the common header because
`ref_msg_seq` correlates them to the request; rejected responses carry one
reason-code byte. This keeps the first exchange small, but clients must retain
their own `client_order_id`.

**Acceptance criteria:**

- [x] Request and response layouts have exact field sizes, field order, and
  byte order.
- [x] The symbol representation and mapping are consistent with client and
  backend domain types.
- [x] Request sequence behavior is defined for the current one-order client.
- [x] Accepted/rejected responses identify the originating client message.
- [x] Syntax errors are distinguished from semantic order rejections, with
  explicit malformed-frame and journaling behavior.
- [x] The chosen design records its reason and trade-off.

**Verification:**

- [x] Add concrete request and response byte examples to the protocol document.
- [x] Compare the request example with the current encoder test vector and list
  any required client updates for the codec task.
- [x] Review the draft against the gateway syntax and engine semantic
  validation boundaries.

**Dependencies:** Task 9.

**Files likely touched:**

- `docs/protocol.md`
- `tasks/plan.md`

**Estimated scope:** Small: 2 files.

### Task 11: Implement pure protocol codecs

- Decode request frames into a typed `WireAddOrderRequest` value and encode
  typed responses under `backend/protocol`.
- Validate framing, lengths, message type/version, and enum ranges only.
- Keep socket I/O and business-semantic validation out of the codec.

**Acceptance criteria:**

- [x] Valid AddOrder frames decode to a `WireAddOrderRequest`.
- [x] Invalid protocol syntax returns a parse error and produces no request object.
- [x] Accepted/rejected results encode to the layouts defined in Task 10.
- [x] Codec code has no socket, clock, or thread dependencies.

**Verification:**

- [x] Add deterministic golden-vector tests for request and response frames.
- [x] Test malformed lengths, unsupported versions/types, and enum ranges.
- [x] Build and run the focused protocol tests.

**Dependencies:** Task 10.

**Files likely touched:**

- `backend/include/stock_exchange/protocol/`
- `backend/src/protocol/`
- `backend/tests/unit/protocol/`
- `backend/CMakeLists.txt`

**Estimated scope:** Medium: 4-5 files.

### Checkpoint: Wire contract and codec

- [x] Request/response byte vectors match the documented contract.
- [x] Focused protocol tests pass.

### Task 12: Implement the initial matching-engine command path

- Define the AddOrder command and result/event types in `matching_core`.
- Implement the pure engine operation using explicit sequence and timestamp
  inputs.
- Cover semantic rejection and insertion into the existing order book.

**Acceptance criteria:**

- [ ] Engine behavior is a pure state/command/sequence/timestamp operation.
- [ ] Symbol, quantity, price, and duplicate-order semantics are validated by
  the engine, not the gateway.
- [ ] Engine outcomes are domain events that the backend can map to protocol
  responses without adding wire-protocol dependencies to `matching_core`.

**Verification:**

- [ ] Add focused deterministic matching-engine tests.
- [ ] Run matching-core tests and the full CTest suite.

**Dependencies:** Existing `OrderBook`; no other planned task.

**Files likely touched:**

- `backend/include/stock_exchange/matching_core/`
- `backend/src/matching_core/`
- `backend/tests/unit/matching_core/`
- `backend/CMakeLists.txt`

**Estimated scope:** Medium: 4-5 files.

### Task 13: Add the sequencer

- Assign a monotonically increasing sequence and timestamp to each
  well-formed command.

**Acceptance criteria:**

- [ ] Sequence numbers are monotonic.
- [ ] Timestamp values are attached to commands and passed explicitly to the
  matching engine.
- [ ] The matching engine remains independent of clocks.

**Verification:**

- [ ] Test sequence assignment and timestamp propagation with fixed values.
- [ ] Run matching-core and sequencer tests.

**Dependencies:** Task 12.

**Files likely touched:**

- `backend/include/stock_exchange/sequencer/`
- `backend/src/sequencer/`
- `backend/tests/unit/sequencer/`
- `backend/CMakeLists.txt`

**Estimated scope:** Medium: 4-5 files.

### Task 14: Add the command journal

- Append sequenced, well-formed commands before engine execution.
- Replay journaled commands in their stored sequence and timestamp order.
- Keep malformed wire frames outside the journal API.

**Acceptance criteria:**

- [ ] Journal records contain the fields defined by the journal format.
- [ ] Append and replay preserve command, sequence, and timestamp values.
- [ ] Journal failures are reported; commands are not processed as successfully
  journaled when append fails.

**Verification:**

- [ ] Test append, replay ordering, incomplete tail handling, and append errors.
- [ ] Verify replay produces the same matching-engine output as live execution.

**Dependencies:** Task 13.

**Files likely touched:**

- `backend/include/stock_exchange/journal/`
- `backend/src/journal/`
- `backend/tests/unit/journal/`
- `backend/CMakeLists.txt`

**Estimated scope:** Medium: 3-5 files.

### Checkpoint: Matching and persistence foundations

- [ ] Matching engine, sequencer, and journal tests pass.
- [ ] Replay output matches live output.

### Task 15: Implement gateway connection and frame ingress

- Add the TCP gateway listener and accept client connections.
- Assign a `SessionId` to each accepted connection and manage its lifetime.
- Assemble complete length-prefixed frames from the TCP byte stream.
- Identify sessions by connection only; do not add credentials or
  authentication in this phase.

**Acceptance criteria:**

- [ ] The listener uses an explicit endpoint configuration.
- [ ] Each accepted connection receives one stable `SessionId`.
- [ ] Session identification does not introduce authentication or credentials.
- [ ] Connection close releases its resources exactly once.
- [ ] Fragmented and coalesced TCP data yields complete frames without loss.

**Verification:**

- [ ] Test successful accept, unavailable endpoint, client disconnect, and
  fragmented/coalesced frame delivery.
- [ ] Run the full CTest suite.

**Dependencies:** Task 9.

**Files likely touched:**

- `backend/include/stock_exchange/gateway/`
- `backend/src/gateway/`
- `backend/tests/unit/gateway/`
- `backend/CMakeLists.txt`

**Estimated scope:** Medium: 4-5 files.

### Task 16: Map decoded requests to domain commands

- Map each decoded `WireAddOrderRequest` to a
  `matching_core::AddOrderCommand`.
- Attach the connection's `SessionId` and convert fields to domain types.
- Keep semantic order validation in `matching_core`.

**Acceptance criteria:**

- [ ] The adapter preserves request fields and adds the owning `SessionId`.
- [ ] Wire syntax validation stays in `backend/protocol`; business validation stays
  in `matching_core`.
- [ ] No malformed frame or failed conversion enters sequencing or journaling.

**Verification:**

- [ ] Test mapping valid wire requests and rejecting failed conversions.
- [ ] Run gateway and full CTest suites.

**Dependencies:** Tasks 11 and 15.

**Files likely touched:**

- `backend/src/gateway/`
- `backend/tests/unit/gateway/`
- `backend/CMakeLists.txt`

**Estimated scope:** Medium: 4-5 files.

### Task 17: Complete the AddOrder response path

- Process the domain command through sequencing, journaling, and the matching
  engine.
- Map the engine outcome to a response value, encode it, and send it on the
  originating connection.
- Return defined syntax errors without creating or journaling a domain command.

**Acceptance criteria:**

- [ ] A valid AddOrder request reaches the engine and produces a correlated
  response.
- [ ] Semantic engine rejections are returned as protocol rejections.
- [ ] The client can receive the complete response frame.

**Verification:**

- [ ] Add a local client/server integration test covering request, journal,
  engine, and response.
- [ ] Run the full CTest suite.

**Dependencies:** Tasks 12, 13, 14, and 16.

**Files likely touched:**

- `backend/src/gateway/`
- `backend/src/`
- `backend/tests/`
- `backend/CMakeLists.txt`
- `CMakeLists.txt`

**Estimated scope:** Medium: 4-5 files.

### Checkpoint: Backend response path

- [ ] A client request receives an accepted or rejected response.
- [ ] Malformed requests are not journaled.
- [ ] The complete test suite passes.

## Rules

- Follow SRP: one responsibility per class, with `main` limited to wiring.
- Follow KISS: no factories, interfaces, managers, or extra abstractions yet.
- Follow YAGNI: add only the class needed for the current step.
- Keep `OrderRequest` as data only.
- Keep client code independent from matching-engine internals.
- Keep `matching_core` independent of transport, clocks, threads, and logging.
- Do not journal malformed frames.

## Out of Scope for the First Backend Slice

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

- None for Task 10. Task 11 implements the documented contract.

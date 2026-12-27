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

The backend has partial foundations, but no end-to-end request path yet. The
version 1 protocol codecs and gateway TCP frame ingress exist. The matching
core has explicit state, engine-generated `OrderId` values, and an in-memory
registry of used `(TraderId, ClientOrderId)` pairs. It also checks ownership
when removing an active order.

The client config now contains a `TraderId` (the local demo defaults to `1`),
but the client does not put it on the wire yet. The gateway currently assigns
`SessionId` values and delivers complete frames to a handler; it does not decode
requests or connect them to the matching core.

Matching, semantic validation, modify/cancel behavior, sequencer, journal,
replay, crash recovery, and the complete gateway response path are still
future work. The protocol docs now state that `SessionId` is routing metadata
and that version 1 omits `TraderId`. The wire-version choice and journal record
layout remain open, so the existing wire path does not yet provide stable
trader ownership.

## Safe Refactor Boundary

`ClientOrderPipeline` receives an `OrderInputReader` and `BinaryFrameEncoder`
by reference and exposes one `run()` operation that returns the encoded
`BinaryFrame`. It remains limited to input and encoding.

Add a `ClientApplication` that coordinates the order pipeline and `TcpClient`.
It does not own streams or sockets. It propagates transport errors to `main`.
Response presentation is not implemented yet; consume the response only when
the end-to-end backend path is connected.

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
- `ticker`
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

- trader ID: locally configured stable identifier; current demo default is `1`
- host: `127.0.0.1` by default
- port: `9000` by default
- connect timeout: explicit finite duration

The trader ID, host, and port remain constructor-configurable. Assign a
different trader ID to each configured client identity. This value is not
transmitted or used by the server until the planned wire-contract update.
`9000` is a development default, not a server contract discovered in the
repository.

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

- Add `TcpClientConfig` with configured TraderId, host, port, and finite timeout.
- Add a small `TcpError` value carrying operation context and `errno`.
- Add the `TcpClient` public interface with `connect`, `send`, `receive`, and
  `close`.
- Keep defaults `127.0.0.1` and `9000`.

**Acceptance criteria:**

- [x] Configuration can override host, port, and timeout.
- [x] Configuration stores the local demo's TraderId; it is not on the wire yet.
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
- The version 1 response format is defined, but the application does not yet
  receive or present responses; that remains part of Task 23.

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

### Completed Tasks 10-11: Initial wire contract and codecs

- [x] Specify and document the initial version 1 AddOrder and response layouts.
- [x] Implement the version 1 request decoder and response encoders.
- [x] Cover golden vectors and malformed frames with focused tests.

The existing version 1 request layout does not carry `TraderId`. The identity
extension is planned separately; do not silently treat the old contract as
already supporting stable trader ownership.

### Phase 5: Matching core and identity

The TCP gateway, client-side TraderId configuration, version 1 codecs, and
matching-engine identity scaffold are already present. The wire format still
omits TraderId, and the engine does not yet execute matching commands.

```text
configured client TraderId
    -> planned versioned AddOrder wire field
    -> gateway decodes complete frame and retains SessionId for routing
    -> sequencer stamps command once
    -> journal records TraderId, client order key, sequence, timestamp
    -> matching core validates and emits domain events
    -> gateway routes response by SessionId and trade reports to both traders
```

### Existing backend foundations (complete)

- [x] Version 1 request decoder and response encoders have focused tests.
- [x] Gateway accepts connections, assigns `SessionId`, and dispatches complete
  frames across fragmented/coalesced TCP reads.
- [x] Matching state reserves `(TraderId, ClientOrderId)` in memory, generates
  engine `OrderId` values, and checks trader ownership on active-order removal.
- [x] Client configuration stores a `TraderId`; the current wire format does
  not carry it.

These are foundations only. Do not count frame ingress as a completed
request-to-engine path, or in-memory identity tracking as crash recovery.

### Task 12: Complete order-book behavior and tests

Implement and test the order-book mechanics needed by the matching engine.
Queue order is price first, then sequence number; timestamps are never priority
keys.

**Acceptance criteria:**

- [ ] Better prices have priority; orders at one price retain sequence order.
- [ ] Removing an order updates both the price level and order index safely.
- [ ] The book supports the operations needed for partial fills and removal
  without losing resting-order priority.

**Verification:**

- [ ] Add deterministic tests for price levels, FIFO priority, removal, and
  partial-quantity updates.
- [ ] Run `OrderBookTest` and the full CTest suite.

**Dependencies:** Existing `OrderBook` insertion/removal implementation.

**Files likely touched:**

- `backend/include/stock_exchange/matching_core/order_book.hpp`
- `backend/src/matching_core/order_book.cpp`
- `backend/tests/unit/matching_core/order_book_test.cpp`

**Estimated scope:** Small to medium: 3 files.

### Task 13: Implement AddOrder matching and semantic rejections

Complete limit AddOrder behavior around the existing identity scaffold. The
engine receives state, command, sequence, and timestamp explicitly, emits
domain events, and performs no I/O, clock access, logging, or threading.

**Acceptance criteria:**

- [ ] Validate configured symbols, positive price and quantity, and duplicate
  `(TraderId, ClientOrderId)` keys in the engine.
- [ ] Generate an engine `OrderId`; never reuse an accepted client-order key
  after fill or removal.
- [ ] Match crossing orders immediately at the resting order's price,
  covering full fills, partial fills (resting and incoming), and multi-level
  matches.
- [ ] Explicitly decide and handle `OrderType::market` in Tier 1 (either
  implement defined market-order execution or explicitly reject it).
- [ ] Preserve price/sequence priority and emit a trade report for both sides.
- [ ] Keep protocol and gateway types out of matching-core public interfaces.

**Verification:**

- [ ] Add deterministic tests for each accepted path and every AddOrder reject.
- [ ] Assert no overfill, no trade outside either limit, and no crossed book
  after matching.
- [ ] Run matching-engine tests and the full CTest suite.

**Dependencies:** Task 12.

**Files likely touched:**

- `backend/include/stock_exchange/matching_core/`
- `backend/src/matching_core/`
- `backend/tests/unit/matching_core/`

**Estimated scope:** Medium: 4-5 files.

### Task 14: Implement cancel, modify, and quantity reconciliation

Add owner-checked cancel/modify behavior. A modify quantity is the new total;
side and symbol cannot change.

**Acceptance criteria:**

- [ ] Only the owning `TraderId` can cancel or modify an order.
- [ ] Reject cancel/modify for unknown or already-closed orders, non-owners,
  and attempts to change side or symbol.
- [ ] Reject a new total quantity that is not greater than the filled quantity.
- [ ] Reducing quantity preserves queue position; increasing quantity or
  changing price loses it.
- [ ] A crossing modify matches immediately at the resting order's price.
- [ ] For each accepted order, total quantity equals filled plus open plus
  cancelled quantity.
- [ ] Filled and cancelled client-order IDs remain reserved.

**Verification:**

- [ ] Add focused success and rejection tests for cancel, modify, and ownership.
- [ ] Assert quantity reconciliation and trade reports to both traders.
- [ ] Run matching-engine tests and the full CTest suite.

**Dependencies:** Task 13.

**Files likely touched:**

- `backend/include/stock_exchange/matching_core/`
- `backend/src/matching_core/`
- `backend/tests/unit/matching_core/`

**Estimated scope:** Medium: 4-5 files.

### Task 15: Add a fixed-seed reference matcher

Build a deliberately simple reference matcher and compare it with the
production matching core.

**Acceptance criteria:**

- [ ] Fixed-seed command sequences produce equivalent trades and remaining
  book state in both matchers.
- [ ] Quantity reconciliation holds throughout the generated sequences.
- [ ] Automatic failure shrinking remains deferred.

**Verification:**

- [ ] Run deterministic differential tests with documented seeds.
- [ ] Run the matching-core and full CTest suites.

**Dependencies:** Tasks 12-14.

**Files likely touched:**

- `backend/tests/reference/`
- `backend/tests/unit/matching_core/`
- `backend/CMakeLists.txt`

**Estimated scope:** Medium: 3-5 files.

### Phase 6: Wire identity, sequencing, and persistence

### Task 16: Decide and document the versioned wire contract

The current version 1 layout is documented and tested, but does not carry
`TraderId`, does not include `OrderId` in `Accepted` (its payload is currently
empty), and defines only `AddOrder`, `Accepted`, and `Rejected`. The protocol
docs now make the identity gap and stable-ownership rules explicit. Decide how
to extend the wire contract without silently changing the current version 1
baseline.

**Acceptance criteria:**

- [ ] Choose whether to introduce a new protocol version or revise version 1
  before it has external consumers.
- [x] Document that version 1 omits `TraderId` and cannot provide stable
  ownership through the current wire path.
- [x] Remove `SessionId`-based order identity and cancel-on-disconnect rules
  from `docs/protocol.md`.
- [x] Document that `SessionId` is routing metadata and that the server trusts
  `TraderId` without authenticating it.
- [ ] Define wire layouts (message type, fields, sizes, offsets, and examples)
  for `TraderId`, `CancelOrder`, `ModifyOrder`, `Cancelled`, `Modified`, and
  `TradeReport`.
- [ ] Check `Accepted` against the contract: current version 1 `Accepted` has
  an empty payload and omits `OrderId`; update the versioned `Accepted` layout
  to carry the engine-generated `OrderId`.
- [ ] Update `docs/protocol.md` with the selected field layouts and
  compatibility behavior after the version decision.
- [ ] Create `docs/design.md` with the identity/version choice, reason, and
  trade-off after the version decision.

**Verification:**

- [ ] Review byte lengths, offsets, version behavior, and examples against the
  chosen contract.
- [ ] Obtain user approval for the compatibility choice before codec changes.

**Dependencies:** Tasks 13-15.

**Files likely touched:**

- `docs/protocol.md`
- `docs/design.md`

**Estimated scope:** Small: 2 files.

### Task 17: Encode the configured TraderId on the client

Flow the existing client-config value into the order request and encode it
according to the approved wire contract.

**Acceptance criteria:**

- [ ] Each configured client uses its own stable `TraderId`; the demo default
  is not presented as unique for multiple clients.
- [ ] The order request includes the configured ID without adding
  authentication.
- [ ] `SessionId` is not used as order identity.

**Verification:**

- [ ] Add client tests proving configured IDs appear in the expected frame.
- [ ] Run client protocol and full CTest suites.

**Dependencies:** Task 16.

**Files likely touched:**

- `include/stock_exchange/client/`
- `src/client/protocol/`
- `tests/unit/client/protocol/`

**Estimated scope:** Medium: 3-5 files.

### Task 18: Decode TraderId in the backend wire request

Update the typed backend request and decoder to read the identity field using
the contract approved in Task 16.

**Acceptance criteria:**

- [ ] `WireAddOrderRequest` contains the decoded `TraderId`.
- [ ] Invalid or incomplete identity bytes produce the protocol-defined error.
- [ ] Protocol code remains independent of gateway and matching-core behavior.

**Verification:**

- [ ] Add valid, malformed, and multi-trader golden-vector tests.
- [ ] Run frame-decoder and full CTest suites.

**Dependencies:** Task 16.

**Files likely touched:**

- `backend/include/stock_exchange/protocol/`
- `backend/src/protocol/`
- `backend/tests/unit/protocol/`

**Estimated scope:** Medium: 3-5 files.

### Task 19: Add the sequencer

Assign one monotonic `SeqNo` and capture each command's arrival timestamp
exactly once before journaling. Pass both values explicitly to the engine.

**Acceptance criteria:**

- [ ] Sequence numbers are monotonic.
- [ ] Matching never reads a clock; timestamps are data, not priority keys.
- [ ] Replaying the same command with the same sequence and timestamp yields
  the same events.

**Verification:**

- [ ] Test sequence assignment and timestamp propagation using fixed inputs.
- [ ] Run sequencer and matching-core tests.

**Dependencies:** Tasks 13-15, 17, and 18.

**Files likely touched:**

- `backend/include/stock_exchange/sequencer/`
- `backend/src/sequencer/`
- `backend/tests/unit/sequencer/`

**Estimated scope:** Small to medium: 3-4 files.

### Task 20: Add the command journal and deterministic replay

Journal well-formed commands with `TraderId`, client-order identity, sequence,
and the single captured arrival timestamp. Malformed frames never enter the
journal.

**Acceptance criteria:**

- [ ] Journal records include `TraderId`; `SessionId` is not used as order
  ownership or recovery identity.
- [ ] Hand each record to the OS with `write()` before acknowledging a change.
- [ ] State the guarantee accurately: process-crash recovery is targeted;
  power-loss durability is not promised and per-order `fsync` is not used.
- [ ] Replay preserves command order, timestamps, queue priority, and events.
- [ ] Journal append failures are surfaced and do not produce success-shaped
  responses.

**Verification:**

- [ ] Test append, replay, incomplete-tail handling, and append failures.
- [ ] Compare live and replayed trade-output hashes.
- [ ] Measure `fsync` cost separately from the normal write path.

**Dependencies:** Task 19.

**Files likely touched:**

- `backend/include/stock_exchange/journal/`
- `backend/src/journal/`
- `backend/tests/unit/journal/`
- `docs/protocol.md`

**Estimated scope:** Medium: 4-5 files.

### Task 21: Implement crash recovery and retry verification

Rebuild matching state by replaying the journal. Snapshots remain deferred.

**Acceptance criteria:**

- [ ] Recovery preserves remaining quantity, queue position, ownership, and
  used `(TraderId, ClientOrderId)` keys.
- [ ] Engine-generated `OrderId` allocation continues without reusing IDs.
- [ ] Repeating a previously accepted client-order key after restart is
  rejected deterministically.
- [ ] Detect and safely handle an incomplete last journal record during
  recovery (truncate only the incomplete tail; fail with an error on mid-file
  corruption).
- [ ] Recovery claims process-crash durability only, not power-loss durability.

**Verification:**

- [ ] Add process-kill (`kill -9`) recovery and retry tests.
- [ ] Add a recovery test with an incomplete last journal record and verify
  prior complete records recover intact.
- [ ] Verify live and recovered state and trade outputs match.
- [ ] Run journal, matching-core, and full CTest suites.

**Dependencies:** Task 20.

**Files likely touched:**

- `backend/src/journal/`
- `backend/src/matching_core/`
- `backend/tests/`

**Estimated scope:** Medium: 4-5 files.

### Phase 7: End-to-end gateway and delivery

### Task 22: Map decoded requests into the backend pipeline

Use the existing gateway frame ingress as the transport foundation. Decode
complete frames, map the trusted `TraderId` and request fields into commands,
then send valid commands through sequencing, journaling, and matching.

**Acceptance criteria:**

- [ ] Malformed frames are rejected before sequencing and are never journaled.
- [ ] Well-formed semantic rejects follow the journal policy and receive
  domain outcomes.
- [ ] `TraderId` determines order ownership; `SessionId` is retained only for
  response routing.
- [ ] Disconnecting a client does not cancel its orders or change ownership.

**Verification:**

- [ ] Test valid request mapping, malformed-frame exclusion, and semantic reject
  handling at the gateway boundary.
- [ ] Run the full CTest suite.

**Dependencies:** Tasks 16-21.

**Files likely touched:**

- `backend/include/stock_exchange/gateway/`
- `backend/src/gateway/`
- `backend/tests/unit/gateway/`

**Estimated scope:** Medium: 3-5 files.

### Task 23: Complete response routing and end-to-end behavior

Map engine outcomes to wire responses, route them to the originating
`SessionId`, and send trade reports to both participating traders.

**Acceptance criteria:**

- [ ] Accepted and rejected requests return correlated responses.
- [ ] Every trade report is delivered to both connected buyer and seller.
- [ ] For a disconnected trader, record the trade and skip live delivery;
  document this limitation explicitly.
- [ ] Reconnecting with a new `SessionId` does not change order ownership.
- [ ] The client receives and handles the complete response frame.

**Verification:**

- [ ] Add end-to-end tests for accepted, rejected, malformed, reconnect,
  disconnected-trader trade recording, and two-sided trade-report flows.
- [ ] Add a many-traders concurrent end-to-end test and run it under
  ThreadSanitizer.
- [ ] Run the full CTest suite.

**Dependencies:** Task 22.

**Files likely touched:**

- `backend/src/gateway/`
- `backend/tests/unit/gateway/`
- `src/client/application/`
- `tests/unit/client/application/`

**Estimated scope:** Medium: 4-5 files.

### Phase 8: Performance and project documentation

### Task 24: Add load tests and report benchmark results

Measure the completed order path before considering optimization.

**Acceptance criteria:**

- [ ] Report throughput and p50, p99, and p99.9 latency.
- [ ] Include hardware, build type, workload, and durability mode.
- [ ] Compare the result with the target of at least 100,000 orders per second.
- [ ] Keep benchmarks in Release builds and measure `fsync` separately.

**Verification:**

- [ ] Run the documented benchmark workload and retain its reproducible command.
- [ ] Run ThreadSanitizer for any threaded code.

**Dependencies:** Task 23.

**Files likely touched:**

- `backend/tests/`
- `backend/CMakeLists.txt`
- `docs/testing_and_benchmarks.md`

**Estimated scope:** Medium: 3-5 files.

### Task 25: Update the README with verified behavior

Document only behavior that has passed the corresponding tests or benchmark.
Mark deferred work explicitly.

**Acceptance criteria:**

- [ ] Explain architecture, build/run, measured results, and limitations.
- [ ] State process-crash versus power-loss guarantees accurately.
- [ ] List deferred snapshots, replication, memory pools, symbol sharding,
  failure shrinking, and replay inspector as future work.

**Verification:**

- [ ] Check documented commands against the repository and benchmark evidence.

**Dependencies:** Task 24.

**Files likely touched:**

- `README.md`

**Estimated scope:** Small: 1 file.

### Checkpoint: Matching correctness

- [ ] Order-book, matching, rejection, modify/cancel, reference matcher, and
  quantity reconciliation tests pass.

### Checkpoint: Persistence and recovery

- [ ] Journal replay matches live output.
- [ ] Process-kill recovery and retry tests pass.

### Checkpoint: End-to-end and performance

- [ ] Gateway routes requests and responses with stable TraderId ownership.
- [ ] Full tests pass and benchmark results include the required context.
- [ ] README reports only verified behavior.

## Rules

- Follow SRP: one responsibility per class, with `main` limited to wiring.
- Follow KISS: no factories, interfaces, managers, or extra abstractions yet.
- Follow YAGNI: add only the class needed for the current step.
- Keep `OrderRequest` as data only.
- Keep client code independent from matching-engine internals.
- Keep `matching_core` independent of transport, clocks, threads, and logging.
- `TraderId` is configured by the client and trusted by the server; it is not
  authentication.
- `SessionId` routes responses only; it is not order identity or ownership.
- Do not journal malformed frames.

## Deferred from Tier 1

- Login/authentication, databases, account ledgers, settlement, risk checks,
  and UI.
- Snapshots, replication, memory pools, symbol sharding until benchmarks
  justify it, automatic failure shrinking, and replay inspector.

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
| TraderId config is mistaken for authentication | High | Document that the configured ID is trusted and not authenticated; keep login out of scope. |
| Stable identity is lost on restart | High | Persist TraderId/client-order keys and rebuild them by journal replay before acknowledging the integrated path. |
| Wire identity breaks the fixed version 1 layout | High | Decide protocol versioning before changing the encoder or decoder; preserve the old layout or explicitly version the new one. |

## Open Questions

- Which wire-versioning policy will carry `TraderId`: introduce a new protocol
  version or revise version 1 before it has external consumers?
- What exact field order and representation will the journal use for `TraderId`
  and optional `SessionId` routing metadata?
- How will the configured symbol set map to `SymbolId` at server startup?
- Should market-order behavior be included in Tier 1? The current wire contract
  is limit-order-only, and the existing `OrderType::market` has no defined
  execution semantics yet.

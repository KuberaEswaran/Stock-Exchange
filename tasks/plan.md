# Implementation Plan: Client Order Flow and Entry-Point Refactor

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
void connect();
void sendRequest(const BinaryFrame& request);
BinaryFrame receiveResponse();
```

Responsibility: TCP communication only.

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

- `include/stock_exchange/client/client_order_pipeline.hpp`
- `src/client/client_order_pipeline.cpp`
- `tests/unit/client_order_pipeline_test.cpp`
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

### Phase 3: Future client stages

### Task 5: Add `TcpClient::connect`

- Connect to the configured backend endpoint.
- Test connection failure and successful local connection.

### Task 6: Add `TcpClient::sendRequest`

- Send the complete binary request.
- Keep sending until all bytes are written.

### Task 7: Add `TcpClient::receiveResponse`

- Receive the response bytes.
- Return the response to the caller.

### Task 8: Add `ResponsePrinter::printResponse`

- Print success or rejection clearly.
- Do not mix printing with TCP or encoding.

### Task 9: Extend the client pipeline with transport and response stages

Keep the top-level flow obvious while preserving the entry-point boundary:

```cpp
ClientOrderPipeline pipeline{input_reader, encoder, client, printer};
pipeline.run();
```

This task must be planned again once the transport and response contracts are
defined. Do not expand the current refactor speculatively.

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
| Refactor changes frame bytes | High | Reuse existing reader and encoder unchanged; compare pipeline output with the existing encoder test vector. |
| Tests only validate internals, not entry behavior | Medium | Build and run the executable with a valid standard-input order at the Phase 2 checkpoint. |
| Existing uncommitted client work is disrupted | Medium | Extend the existing plan and preserve current public APIs; do not rewrite completed tasks. |

## Open Questions

- What TCP endpoint configuration and response contract should be used before
  adding transport stages?
- Should future pipeline stages return a result or report through a printer?
  Defer this decision until the server response format exists.

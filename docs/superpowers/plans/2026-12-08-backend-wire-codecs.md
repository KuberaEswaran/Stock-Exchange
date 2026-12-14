# Backend Wire Codec Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Place backend code under `backend/` and implement pure version 1 AddOrder request decoding and Accepted/Rejected response encoding.

**Architecture:** Keep `backend/` as the physical boundary for matching-core code, backend wire codecs, and backend tests. The wire-protocol module converts complete byte frames to and from typed wire messages; it performs syntax validation only. It has no socket, matching, journal, clock, or thread responsibilities.

**Tech Stack:** C++23, CMake, GoogleTest 1.14.0, Linux/WSL2.

**Spec:** [protocol.md](../../protocol.md), [plan.md](../../../tasks/plan.md)

## Global Constraints

- The project uses C++23 and builds on Linux in WSL2.
- Keep all backend source, public headers, and tests inside `backend/`.
- Public matching-core headers remain included as `<stock_exchange/matching_core/...>`.
- Matching-core logic has no I/O, threads, logging, or clock calls.
- The gateway validates syntax only; matching-core validates order semantics.
- Prices are integer ticks; do not use floating-point prices.
- Do not add authentication, risk checks, settlement, replication, or databases.
- Malformed frames must not receive a sequence number or enter the journal.

---

## Target File Structure

```text
backend/
├── CMakeLists.txt
├── include/
│   └── stock_exchange/
│       ├── matching_core/
│       │   ├── domain_types.hpp
│       │   ├── matching_engine.hpp
│       │   ├── order.hpp
│       │   └── order_book.hpp
│       └── protocol/
│           ├── frame_decoder.hpp
│           ├── frame_encoder.hpp
│           └── messages.hpp
├── src/
│   ├── matching_core/
│   │   ├── matching_engine.cpp
│   │   └── order_book.cpp
│   └── protocol/
│       ├── frame_decoder.cpp
│       └── frame_encoder.cpp
└── tests/
    └── unit/
        ├── matching_core/
        │   └── order_book_test.cpp
        └── protocol/
            ├── frame_decoder_test.cpp
            └── frame_encoder_test.cpp
```

The root `CMakeLists.txt` remains the project build entry point and adds the
backend subdirectory. Client code and client tests stay where they are. Add
future backend modules such as `gateway/`, `sequencer/`, `journal/`, and
`snapshot/` under `backend/` only when their implementation tasks begin; do
not create empty directories now.

## Interfaces

The wire module must not use matching-core types. Define wire-owned types in
`messages.hpp`:

```cpp
#include <array>
#include <cstdint>
#include <vector>

namespace stock_exchange::protocol {

using Frame = std::vector<std::uint8_t>;

enum class WireSide : std::uint8_t {
    buy = 0,
    sell = 1,
};

struct WireAddOrderRequest {
    std::uint64_t client_msg_seq{};
    WireSide side{};
    std::array<std::uint8_t, 4> ticker{};
    std::int64_t price_ticks{};
    std::uint64_t quantity{};
    std::uint64_t client_order_id{};
};

enum class RejectionReason : std::uint8_t {
    malformed_request = 1,
    unknown_symbol = 2,
    invalid_price = 3,
    invalid_quantity = 4,
    duplicate_order = 5,
};

struct AcceptedResponse {
    std::uint64_t ref_msg_seq{};
};

struct RejectedResponse {
    std::uint64_t ref_msg_seq{};
    RejectionReason reason{};
};

}  // namespace stock_exchange::protocol
```

`frame_decoder.hpp` includes `<expected>`, `<optional>`, and `<span>`, then
defines:

```cpp
enum class DecodeErrorCode {
    invalid_frame_length,
    invalid_payload_length,
    invalid_message_type,
    unsupported_version,
    invalid_side,
    invalid_ticker,
};

struct DecodeError {
    DecodeErrorCode code{};
    std::optional<std::uint64_t> client_msg_seq;
};

std::expected<WireAddOrderRequest, DecodeError> decodeAddOrder(
    std::span<const std::uint8_t> frame);
```

`DecodeError` contains an error code and an optional decoded
`client_msg_seq`. The gateway uses the error code to distinguish an
unrecoverable frame length from a decodable malformed message. A missing
sequence means the malformed response must use `ref_msg_seq = 0`.

`frame_encoder.hpp` exposes:

```cpp
Frame encodeAccepted(const AcceptedResponse& response);
Frame encodeRejected(const RejectedResponse& response);
```

The decoder receives one complete frame, including the two-byte length prefix.
It validates framing, message type/version, payload size, side, and ticker
syntax. It does not reject a negative price or zero quantity; those are
semantic decisions for matching-core.

## Task 1: Move Existing Backend Code Under `backend/`

**Files:**

- Move: `include/stock_exchange/matching_core/*.hpp` to `backend/include/stock_exchange/matching_core/`
- Move: `src/matching_core/*.cpp` to `backend/src/matching_core/`
- Move: `tests/unit/order_book_test.cpp` to `backend/tests/unit/matching_core/order_book_test.cpp`
- Create: `backend/CMakeLists.txt`
- Modify: root `CMakeLists.txt`
- Modify: `docs/protocol.md`
- Modify: `tasks/plan.md`
- Modify: `tasks/todo.md`

**Interfaces:**

- Preserve the `matching_core` CMake target name and public include spelling.
- Keep `client_request` linked to `matching_core`; its public headers currently use matching-core domain types.
- The root build calls `add_subdirectory(backend)` after GoogleTest and testing are enabled.

- [x] **Step 1: Establish a passing baseline in WSL2**

Run:

```powershell
wsl.exe --cd "D:\Project\Trading_Systems\Stock-Exchange" -- cmake -S . -B build
wsl.exe --cd "D:\Project\Trading_Systems\Stock-Exchange" -- cmake --build build
wsl.exe --cd "D:\Project\Trading_Systems\Stock-Exchange" -- ctest --test-dir build --output-on-failure
```

Expected: configure and build succeed; all existing tests pass.

- [x] **Step 2: Move matching-core files and its test**

Place the four public headers under `backend/include/stock_exchange/matching_core/`,
the two implementation files under `backend/src/matching_core/`, and the order
book test under `backend/tests/unit/matching_core/`. Preserve their contents
and include spellings.

- [x] **Step 3: Move matching-core CMake targets into `backend/CMakeLists.txt`**

Define `matching_core` and `order_book_test` in `backend/CMakeLists.txt`.
Use `backend/include` as the public include directory. Keep GoogleTest test
discovery for `order_book_test`.

In the root `CMakeLists.txt`, enable testing and include `GoogleTest` before
`add_subdirectory(backend)`. Remove the old root definitions of
`matching_core` and `order_book_test`. Leave all client targets and tests in
the root build. Do not change the `client_request` target name or its link to
`matching_core`.

- [x] **Step 4: Update backend path references**

Update the source-layout paragraph in `docs/protocol.md` to reference
`backend/include/stock_exchange/matching_core/` and `backend/src/matching_core/`.
Update Task 11's likely file paths in `tasks/plan.md` to use `backend/`.
Mark Task 10 and its completed checklist items as done in `tasks/todo.md`.

- [x] **Step 5: Reconfigure and verify the move**

Run the three WSL2 commands from Step 1 again.

Expected: all existing tests pass, including the order-book test and client
tests. The client continues to include matching-core headers through the
unchanged `<stock_exchange/matching_core/...>` path.

- [ ] **Step 6: Commit the structural move**

```bash
git add -A -- CMakeLists.txt backend docs/protocol.md tasks/plan.md tasks/todo.md include/stock_exchange/matching_core src/matching_core tests/unit/order_book_test.cpp
git commit -m "refactor: place backend code under backend directory"
```

## Task 2: Decode Version 1 AddOrder Frames

**Files:**

- Create: `backend/include/stock_exchange/protocol/messages.hpp`
- Create: `backend/include/stock_exchange/protocol/frame_decoder.hpp`
- Create: `backend/src/protocol/frame_decoder.cpp`
- Create: `backend/tests/unit/protocol/frame_decoder_test.cpp`
- Modify: `backend/CMakeLists.txt`

**Interfaces:**

- Consumes: the byte contract and AddOrder example in `docs/protocol.md`.
- Produces: `WireAddOrderRequest` and `decodeAddOrder()` as defined above.
- Use `std::span<const std::uint8_t>` for input and `std::expected` for parse success or error.
- The error code distinguishes invalid/unrecoverable length from a malformed message whose common header was decoded. Preserve the decoded sequence in the latter error.

- [x] **Step 1: Add decoder tests before implementation**

Use the 41-byte AddOrder example from `docs/protocol.md`:

```cpp
constexpr std::array<std::uint8_t, 41> add_order_frame{
    0x27, 0x00, 0x01, 0x01,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x41, 0x41, 0x50, 0x4C,
    0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
    0x18, 0x17, 0x16, 0x15, 0x14, 0x13, 0x12, 0x11,
    0x28, 0x27, 0x26, 0x25, 0x24, 0x23, 0x22, 0x21,
};

const auto result = decodeAddOrder(add_order_frame);
ASSERT_TRUE(result.has_value());
EXPECT_EQ(result->client_msg_seq, 0);
EXPECT_EQ(result->side, WireSide::buy);
EXPECT_EQ(result->ticker, (std::array<std::uint8_t, 4>{'A', 'A', 'P', 'L'}));
EXPECT_EQ(result->price_ticks, 0x0807060504030201);
EXPECT_EQ(result->quantity, 0x1112131415161718);
EXPECT_EQ(result->client_order_id, 0x2122232425262728);
```

Add focused tests for zero body length, body lengths below 10 and above 39,
body length other than 39, a supplied frame size that does not match its
length prefix, unsupported type/version, invalid side, invalid ticker
characters, lowercase ticker bytes, and non-trailing NUL padding. For errors
after a decodable common header, assert the error retains `client_msg_seq`.
For unrecoverable lengths, assert it is absent. Do not test TCP fragmentation
here; the gateway owns assembly of complete frames.

- [x] **Step 2: Add the typed wire messages and decoder declarations**

Add `messages.hpp`, `DecodeError`, and the `decodeAddOrder()` declaration.
Add the decoder test target to `backend/CMakeLists.txt`. Add a temporary
decoder implementation that returns `invalid_payload_length` for every input,
so the test executable links while the valid-vector test fails.

- [x] **Step 3: Run the decoder tests and confirm the valid case fails**

Configure and build the backend test target, then run:

```powershell
wsl.exe --cd "D:\Project\Trading_Systems\Stock-Exchange" -- ctest --test-dir build -R FrameDecoder --output-on-failure
```

Expected: the valid-vector test fails because the temporary implementation
returns an error.

- [x] **Step 4: Implement the wire request decoder**

Decode little-endian integers without unaligned loads or out-of-bounds reads.
Require a frame length prefix that matches the supplied complete frame.
Classify body lengths 0, below 10, or above 39 as `invalid_frame_length` with
no sequence. For a decodable message header, classify an AddOrder body length
other than 39, unsupported type/version, invalid side, or invalid ticker as a
recoverable error and preserve `client_msg_seq`.
When the supplied span disagrees with a valid length prefix, return
`invalid_payload_length`; preserve the sequence if the common header is
available.

Require message type 1, version 1, side 0 or 1, and four uppercase ASCII
ticker bytes with only trailing NUL padding. Preserve the ticker as four
bytes. Do not apply symbol, price, quantity, or duplicate-order business
rules.

- [x] **Step 5: Re-run decoder tests and review error boundaries**

Run the focused CTest command. Confirm malformed frames return an error and
never a request object. Confirm negative price and zero quantity are decoded
as values for later semantic validation rather than rejected by the codec.

- [ ] **Step 6: Commit the decoder**

```bash
git add backend
git commit -m "feat: decode version one add order frames"
```

## Task 3: Encode Accepted and Rejected Responses

**Files:**

- Create: `backend/include/stock_exchange/protocol/frame_encoder.hpp`
- Create: `backend/src/protocol/frame_encoder.cpp`
- Create: `backend/tests/unit/protocol/frame_encoder_test.cpp`
- Modify: `backend/include/stock_exchange/protocol/messages.hpp`
- Modify: `backend/CMakeLists.txt`

**Interfaces:**

- Consumes: `AcceptedResponse`, `RejectedResponse`, and `RejectionReason`.
- Produces: `encodeAccepted()` and `encodeRejected()`, returning a complete frame including the two-byte length prefix.
- The response encoder has no dependency on gateway, matching-core, journal, clocks, or sockets.

- [x] **Step 1: Add golden-vector tests before implementation**

Test `encodeAccepted({.ref_msg_seq = 0})` against:

```text
0A 00 02 01 00 00 00 00 00 00 00 00
```

Test `encodeRejected({.ref_msg_seq = 0, .reason = RejectionReason::unknown_symbol})`
against:

```text
0B 00 03 01 00 00 00 00 00 00 00 00 02
```

Also test a non-zero reference sequence so little-endian encoding is verified
for all eight bytes. Add one assertion for each rejection code from 1 through 5.

- [x] **Step 2: Add encoder declarations and a failing stub**

Declare `encodeAccepted()` and `encodeRejected()` and add a temporary
implementation that returns an empty `Frame`. Add the encoder test target to
`backend/CMakeLists.txt`.

- [x] **Step 3: Run the encoder tests and confirm they fail**

Run:

```powershell
wsl.exe --cd "D:\Project\Trading_Systems\Stock-Exchange" -- ctest --test-dir build -R FrameEncoder --output-on-failure
```

Expected: tests fail because the temporary implementation returns empty frames.

- [x] **Step 4: Implement the response encoders**

Encode message type, version 1, `ref_msg_seq`, and response payload in the
documented little-endian layout. Accepted has an empty payload and body length
10. Rejected has one reason byte and body length 11.

- [x] **Step 5: Add deterministic random-byte robustness coverage**

Add a fixed-seed GoogleTest that generates 4,096 random byte vectors with
lengths from 0 through 64 and calls `decodeAddOrder()` for each vector. Assert
that the call returns either a decoded request or a structured error without
throwing or crashing. Keep the seed fixed so the test is repeatable.

- [x] **Step 6: Run focused and full verification**

Run the focused wire-protocol tests, then:

```powershell
wsl.exe --cd "D:\Project\Trading_Systems\Stock-Exchange" -- cmake --build build
wsl.exe --cd "D:\Project\Trading_Systems\Stock-Exchange" -- ctest --test-dir build --output-on-failure
```

Expected: all wire-protocol golden and malformed-input tests pass, and the
complete client and backend test suite passes.

- [ ] **Step 7: Commit the response codec**

```bash
git add backend
git commit -m "feat: encode version one order responses"
```

## Acceptance Criteria

- Backend implementation, headers, and tests are physically under `backend/`.
- Existing client builds and tests pass without changing its public include paths.
- AddOrder bytes in the contract decode into a typed wire request.
- Malformed wire syntax produces structured errors and no request object.
- Semantic order decisions remain outside the wire-protocol module.
- Accepted and Rejected response bytes match the version 1 examples exactly.
- The codec uses no sockets, clocks, threads, or matching-engine implementation.

## Out of Scope

- TCP gateway and connection/session management.
- Sequencer, command journal, replay, and snapshots.
- Matching-engine command processing and business validation.
- Client-side response reading and presentation.
- Authentication, retries, and durable idempotency.

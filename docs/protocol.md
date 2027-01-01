# Protocol, Gateway and Journal

The public matching-core C++ headers are located under
`backend/include/stock_exchange/matching_core/`. Implementation files remain
under `backend/src/matching_core/`. Code should include public headers through
paths such as `<stock_exchange/matching_core/order.hpp>`.

> **Implementation status:** Tasks 17–18 updated the client encoder and
> backend codecs for revised version 1 `AddOrder` (includes `TraderId`),
> `Accepted` (includes `OrderId`), and `Rejected` (reason codes `1`–`14`).
> `CancelOrder`, `ModifyOrder`, `Cancelled`, `Modified`, `TradeReport`, and the
> gateway-to-matching-core connection remain **planned** (Tasks 19–23).

## 1. Wire protocol

- Integers are big-endian. Signed prices use two's-complement `i64`.
- A frame is `[u16 length][u8 message_type][u8 version][u64 sequence][payload]`.
  `length` counts bytes after the two-byte length field, including the 10-byte
  message header (`type` + `version` + `sequence`) and the payload.
  Total frame size is `2 + length` (`12 + payload_size`).
- `version` is `1`.
- The eight-byte sequence field is `client_msg_seq` on requests and
  `ref_msg_seq` on responses. Responses echo the request value.
- The sequence value is a correlation token, not an ordering key. The server
  does not validate or enforce it. The current one-order client sends zero.
- **Compatibility behavior:** The client encoder and backend codecs now use
  the revised version 1 `AddOrder` (length `47`) and `Accepted` (length `18`)
  layouts. Pre-revision 39-byte `AddOrder` frames are rejected as
  `MalformedRequest` (invalid payload length).

### Message types (approved revised v1)

| Type | Name | Direction | Payload | `length` | Total Frame | Status |
|---:|---|---|---:|---:|---:|---|
| `1` | `AddOrder` | Request | 37 bytes | `47` (`00 2F`) | 49 bytes | Implemented (Tasks 17–18) |
| `2` | `Accepted` | Response | 8 bytes | `18` (`00 12`) | 20 bytes | Implemented (Task 18) |
| `3` | `Rejected` | Response | 1 byte | `11` (`00 0B`) | 13 bytes | Implemented (codes `1`–`14`, Task 18) |
| `4` | `CancelOrder` | Request | 16 bytes | `26` (`00 1A`) | 28 bytes | Planned |
| `5` | `ModifyOrder` | Request | 37 bytes | `47` (`00 2F`) | 49 bytes | Planned |
| `6` | `Cancelled` | Response | 28 bytes | `38` (`00 26`) | 40 bytes | Planned |
| `7` | `Modified` | Response | 44 bytes | `54` (`00 36`) | 56 bytes | Planned |
| `8` | `TradeReport` | Response | 37 bytes | `47` (`00 2F`) | 49 bytes | Planned |

### Shared field encodings

- `side`: `u8`; `0` is buy and `1` is sell.
- `ticker`: four bytes. Characters are uppercase ASCII `A-Z` or digits `0-9`;
  shorter tickers are padded at the end with NUL bytes (`00`). Client input
  accepts 1–4 ASCII letters or digits and normalizes lowercase to uppercase
  before encoding. The wire decoder preserves ticker text; a downstream adapter
  maps it to a `SymbolId`. Symbol existence is a business rule, not wire
  syntax.
- `trader_id`, `order_id`, `client_order_id`, `quantity`, `sequence`: `u64`.
- `price_ticks`, `new_price_ticks`: signed `i64` (integer ticks only).
- The server trusts the client-supplied `TraderId`; this is **not**
  authentication. `SessionId` identifies the TCP connection for response
  routing only and is never order identity or ownership.

### Revised v1 request layouts (`AddOrder` implemented; cancel/modify planned)

All requests start with `[0..1] length`, `[2] message_type`, `[3] version=1`,
`[4..11] client_msg_seq`.

#### `AddOrder` (type `1`, 37-byte payload, `length = 47`, 49-byte frame)

Represents a limit order (no order-type field).

| Offset | Field | Type | Size |
|---:|---|---|---:|
| `12..19` | `trader_id` | `u64` | 8 |
| `20` | `side` | `u8` | 1 |
| `21..24` | `ticker` | ASCII + NUL | 4 |
| `25..32` | `price_ticks` | `i64` | 8 |
| `33..40` | `quantity` | `u64` | 8 |
| `41..48` | `client_order_id` | `u64` | 8 |

#### `CancelOrder` (type `4`, 16-byte payload, `length = 26`, 28-byte frame)

| Offset | Field | Type | Size |
|---:|---|---|---:|
| `12..19` | `trader_id` | `u64` | 8 |
| `20..27` | `order_id` | `u64` | 8 |

#### `ModifyOrder` (type `5`, 37-byte payload, `length = 47`, 49-byte frame)

`new_total_quantity` is the full order size (filled + open), not just remaining
open quantity. `ticker` and `side` must match the existing order.

| Offset | Field | Type | Size |
|---:|---|---|---:|
| `12..19` | `trader_id` | `u64` | 8 |
| `20..27` | `order_id` | `u64` | 8 |
| `28..31` | `ticker` | ASCII + NUL | 4 |
| `32` | `side` | `u8` | 1 |
| `33..40` | `new_price_ticks` | `i64` | 8 |
| `41..48` | `new_total_quantity` | `u64` | 8 |

### Revised v1 response layouts (`Accepted`/`Rejected` implemented; others planned)

All responses start with `[0..1] length`, `[2] message_type`, `[3] version=1`,
`[4..11] ref_msg_seq`.

#### `Accepted` (type `2`, 8-byte payload, `length = 18`, 20-byte frame)

| Offset | Field | Type | Size |
|---:|---|---|---:|
| `12..19` | `order_id` | `u64` | 8 |

Carries the engine-generated `OrderId` so the client can later send
`CancelOrder` and `ModifyOrder`.

#### `Rejected` (type `3`, 1-byte payload, `length = 11`, 13-byte frame)

| Offset | Field | Type | Size |
|---:|---|---|---:|
| `12` | `reason_code` | `u8` | 1 |

Rejected response codes (codes `1`–`14` are defined in `messages.hpp`):

- `1`: `MalformedRequest` — invalid frame syntax, unsupported type/version,
  invalid side, or invalid ticker encoding.
- `2`: `UnknownSymbol`.
- `3`: `InvalidPrice`.
- `4`: `InvalidQuantity` (zero on `AddOrder`, or not greater than
  `filled_quantity` on `ModifyOrder`).
- `5`: `DuplicateOrder` for the same `(TraderId, ClientOrderId)`.
- `6`: `UnsupportedOrderType`.
- `7`: `OrderNotFound`.
- `8`: `WrongOwner`.
- `9`: `OrderNotOpen` (order is already filled or cancelled).
- `10`: `CannotChangeSymbol`.
- `11`: `CannotChangeSide`.
- `12`: `OrderIdExhausted`.
- `13`: `OrderIdCollision`.
- `14`: `JournalWriteFailed` — journal append failed; request was not accepted.

Codes `2`–`13` describe semantic order rejections, not wire syntax errors.
Code `14` reports a persistence failure without returning a success-shaped
response.

#### `Cancelled` (type `6`, 28-byte payload, `length = 38`, 40-byte frame)

| Offset | Field | Type | Size |
|---:|---|---|---:|
| `12..19` | `order_id` | `u64` | 8 |
| `20..27` | `client_order_id` | `u64` | 8 |
| `28..31` | `ticker` | ASCII + NUL | 4 |
| `32..39` | `cancelled_quantity` | `u64` | 8 |

#### `Modified` (type `7`, 44-byte payload, `length = 54`, 56-byte frame)

| Offset | Field | Type | Size |
|---:|---|---|---:|
| `12..19` | `order_id` | `u64` | 8 |
| `20..27` | `client_order_id` | `u64` | 8 |
| `28..31` | `ticker` | ASCII + NUL | 4 |
| `32..39` | `new_price_ticks` | `i64` | 8 |
| `40..47` | `new_total_quantity` | `u64` | 8 |
| `48..55` | `open_quantity` | `u64` | 8 |

#### `TradeReport` (type `8`, 37-byte payload, `length = 47`, 49-byte frame)

Sent separately to both the buyer and the seller. Each trader receives only
their own `order_id` and `side` (no counterparty IDs). The triggering order
receives its request's `client_msg_seq` in `ref_msg_seq`; the waiting order
receives `0` unless the gateway tracks its original `client_msg_seq`.

| Offset | Field | Type | Size |
|---:|---|---|---:|
| `12..19` | `order_id` | `u64` | 8 |
| `20` | `side` | `u8` | 1 |
| `21..24` | `ticker` | ASCII + NUL | 4 |
| `25..32` | `price_ticks` | `i64` | 8 |
| `33..40` | `quantity` | `u64` | 8 |
| `41..48` | `sequence` | `u64` | 8 |

### Revised v1 byte examples (planned)

Spaces separate bytes; line breaks group fields.

`AddOrder`: `trader_id=1`, buy `AAPL`, `client_msg_seq=0`, representative
big-endian price, quantity, and client order ID:

```text
00 2F
01 01 00 00 00 00 00 00 00 00
00 00 00 00 00 00 00 01
00
41 41 50 4C
08 07 06 05 04 03 02 01
11 12 13 14 15 16 17 18
21 22 23 24 25 26 27 28
```

`Accepted`: `ref_msg_seq=0`, `order_id=1`:

```text
00 12
02 01 00 00 00 00 00 00 00 00
00 00 00 00 00 00 00 01
```

`Rejected`: `ref_msg_seq=0`, `UnknownSymbol` (`02`) — unchanged from baseline:

```text
00 0B
03 01 00 00 00 00 00 00 00 00
02
```

`CancelOrder`: `client_msg_seq=2`, `trader_id=1`, `order_id=1`:

```text
00 1A
04 01 00 00 00 00 00 00 00 02
00 00 00 00 00 00 00 01
00 00 00 00 00 00 00 01
```

`ModifyOrder`: `client_msg_seq=3`, `trader_id=1`, `order_id=1`, buy `AAPL`,
`new_price_ticks=100`, `new_total_quantity=10`:

```text
00 2F
05 01 00 00 00 00 00 00 00 03
00 00 00 00 00 00 00 01
00 00 00 00 00 00 00 01
41 41 50 4C
00
00 00 00 00 00 00 00 64
00 00 00 00 00 00 00 0A
```

`Cancelled`: `ref_msg_seq=2`, `order_id=1`, `client_order_id=42`, `AAPL`,
`cancelled_quantity=5`:

```text
00 26
06 01 00 00 00 00 00 00 00 02
00 00 00 00 00 00 00 01
00 00 00 00 00 00 00 2A
41 41 50 4C
00 00 00 00 00 00 00 05
```

`Modified`: `ref_msg_seq=3`, `order_id=1`, `client_order_id=42`, `AAPL`,
`new_price_ticks=100`, `new_total_quantity=10`, `open_quantity=7`:

```text
00 36
07 01 00 00 00 00 00 00 00 03
00 00 00 00 00 00 00 01
00 00 00 00 00 00 00 2A
41 41 50 4C
00 00 00 00 00 00 00 64
00 00 00 00 00 00 00 0A
00 00 00 00 00 00 00 07
```

`TradeReport`: `ref_msg_seq=0`, `order_id=1`, buy `AAPL`, `price_ticks=100`,
`quantity=3`, `sequence=7`:

```text
00 2F
08 01 00 00 00 00 00 00 00 00
00 00 00 00 00 00 00 01
00
41 41 50 4C
00 00 00 00 00 00 00 64
00 00 00 00 00 00 00 03
00 00 00 00 00 00 00 07
```

### Framing

TCP is a byte stream. One `recv` may return half a message or several messages. The gateway keeps a per-connection read buffer, extracts complete frames by the length prefix, and keeps leftover bytes for the next read.

### Malformed input

- For the implemented `AddOrder` decoder, the largest inbound message body
  is `47` bytes (`AddOrder` and planned `ModifyOrder`).
- A zero length, a length below the 10-byte message header, or a length above
  the active maximum inbound body length is not safely recoverable. Send
  `Rejected{MalformedRequest, ref_msg_seq=0}` and close the connection.
- If the header is decodable but the payload length/content, message type,
  version, side, or ticker is invalid, send
  `Rejected{MalformedRequest, ref_msg_seq=client_msg_seq}` and keep the
  connection open.
- A malformed request never receives a `SeqNo`, is never journaled, and does
  not enter the sequenced pipeline.
- A well-formed request with a semantic rejection receives a `SeqNo` and is
  journaled before engine processing, then returns its semantic rejection code.

## 2. Gateway and sessions

- Non-blocking sockets with `epoll`.
- Per connection: read buffer, bounded write buffer.
- Accept assigns a `SessionId` from a counter. It identifies the connection for
  response routing only; it is not order identity or ownership.
- The client supplies a trusted, stable `TraderId`. Reconnecting with a new
  `SessionId` must preserve the same trader ownership. This association is not
  implemented in the current gateway path.
- Required Tier 1 behavior, not yet implemented: closing a connection does not
  cancel the trader's resting orders.
- **Slow client policy:** if the write buffer passes its cap, disconnect that client. The engine never blocks on a slow reader.
- Output events carry a target `SessionId` and are routed to that connection.
- Gateway does no business validation. The versioned `TraderId` wire contract
  and gateway-to-engine adapter remain planned.

## 3. Sequencer

- One place assigns `SeqNo` and `Timestamp`, when the message is received.
- **`SeqNo` is the ordering key.** Timestamps can tie or step backwards, so they are data only.
- "Earlier order" means lower `SeqNo`, not the trader's own clock.

## 4. Journal

Planned record fields; the layout is not finalized or implemented:

| Field | Size |
|---|---|
| length | u16 |
| seq | u64 |
| timestamp | u64 |
| trader_id | TBD |
| session_id (optional) | TBD; routing metadata only |
| client_msg_seq | u64 |
| msg type | u8 |
| payload | fixed per type |
| crc32 | u32 |

Each journaled order command must include `TraderId`. `SessionId`, if retained,
is correlation or routing metadata only and must not determine ownership. The
file header holds a format version and symbol table so replay uses the same
symbols as the live run.

### Write path

1. Sequencer stamps the command.
2. Journal appends it.
3. Engine processes it. The engine never sees a command that is not journaled.

### Durability

- Planned design: single append-only file, buffered writes, **no fsync per
  order**.
- Optional future group commit: fsync every N milliseconds.
- Planned acknowledgement path hands the complete journal record to the OS
  with `write()` before responding.
- This targets process-crash recovery after the write handoff. Power loss or OS
  crash may still lose the last few records.
- Measure `fsync` cost separately. Do not claim per-order `fsync` durability or
  throughput without benchmark evidence.
- Replication is out of Tier 1 scope.

### Replay

- Read records in order and feed the engine with the stored `seq` and `timestamp`. The engine never reads a clock.
- A half-written tail record fails the length or CRC check and is truncated. A CRC failure in the middle of the file is an ERROR.
- Planned recovery restores remaining quantity, queue position, trader
  ownership, and used `(TraderId, ClientOrderId)` keys.
- Required recovery behavior, not yet implemented: do not synthesize order
  cancellation for sessions that disappeared during restart. A reconnect uses
  a new `SessionId` with the same `TraderId`.
- Determinism check: hash of live trades equals hash of replayed trades.

## 5. Open questions

- Exact journal record field order and padding.
- Group-commit interval, if used.
- Future message-family frame limits and write-buffer cap values.
- Whether partitions share one journal file or each have their own (current plan: each their own).
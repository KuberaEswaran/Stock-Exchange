# Protocol, Gateway and Journal

The public matching-core C++ headers are located under
`backend/include/stock_exchange/matching_core/`. Implementation files remain
under `backend/src/matching_core/`. Code should include public headers through
paths such as `<stock_exchange/matching_core/order.hpp>`.

> **Implementation status:** All revised version 1 request/response codecs,
> `Sequencer`, `CommandJournal`, crash recovery, `ExchangePipeline` (Task 22),
> `Gateway` outbound delivery, `SessionRouter`, `ExchangeServer`,
> `server_main.cpp`, and client response receiving (Task 23) are implemented.
> Trades for disconnected traders remain recorded in matching state and the
> journal; live TCP `TradeReport` delivery is skipped while disconnected.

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
| `4` | `CancelOrder` | Request | 16 bytes | `26` (`00 1A`) | 28 bytes | Implemented (Task 22) |
| `5` | `ModifyOrder` | Request | 37 bytes | `47` (`00 2F`) | 49 bytes | Implemented (Task 22) |
| `6` | `Cancelled` | Response | 28 bytes | `38` (`00 26`) | 40 bytes | Implemented (Task 22) |
| `7` | `Modified` | Response | 44 bytes | `54` (`00 36`) | 56 bytes | Implemented (Task 22) |
| `8` | `TradeReport` | Response | 37 bytes | `47` (`00 2F`) | 49 bytes | Implemented (Task 22) |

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

### Revised v1 request layouts (implemented)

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

### Revised v1 response layouts (implemented)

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

- For the implemented request decoder, the largest inbound message body
  is `47` bytes (`AddOrder` and `ModifyOrder`).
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
  `SessionId` preserves the same trader ownership (`SessionRouter` rebinds
  routing only and never touches `matching_core`).
- Closing a connection does not cancel the trader's resting orders. If a trade
  executes while a trader is disconnected, the trade is still recorded in
  `MatchingState` and the journal, and live TCP delivery is skipped.
- **Slow client policy:** if the write buffer passes `max_write_buffer_bytes`
  (default 1 MiB), disconnect that client. The engine never blocks on a slow
  reader.
- Output events carry a target `SessionId` and are routed to that connection.
- Gateway does no business validation.

## 3. Sequencer

- One place assigns `SeqNo` and `Timestamp`, when the message is received.
- **`SeqNo` is the ordering key.** Timestamps can tie or step backwards, so they are data only.
- "Earlier order" means lower `SeqNo`, not the trader's own clock.

## 4. Journal

Implemented in `backend/src/journal/` (Task 20); `kill -9` process-crash
recovery tests (Task 21) and gateway wiring (Tasks 22–23) remain planned.

All integers are big-endian. `SessionId` is never stored as ownership or
recovery identity; every command record carries `TraderId`.

**File header** (`12 + 4 * symbol_count` bytes):

| Field | Size | Value |
|---|---|---|
| magic | 4 bytes | `"SEJL"` |
| format_version | u32 | `1` |
| symbol_count | u32 | number of registered symbols |
| symbols | `symbol_count * 4` bytes | `SymbolId` values (`u32`) |

**Record layout** (`2 + body_length + 4` bytes):

| Field | Size | Notes |
|---|---|---|
| body_length | u16 | bytes after `body_length` and before `crc32` |
| sequence | u64 | monotonic `SeqNo` from `Sequencer` |
| timestamp | u64 | single arrival timestamp (data only) |
| command_type | u8 | `1 = AddOrder`, `2 = CancelOrder`, `3 = ModifyOrder` |
| payload | fixed per type | see below |
| crc32 | u32 | IEEE 802.3 CRC-32 over `[body_length + body]` |

**Command payloads:**

- `AddOrder` (38 bytes, `body_length = 55`, total `61` bytes): `trader_id`
  (`u64`), `client_order_id` (`u64`), `symbol` (`u32`), `side` (`u8`),
  `type` (`u8`), `price` (`i64`), `quantity` (`u64`).
- `CancelOrder` (16 bytes, `body_length = 33`, total `39` bytes): `trader_id`
  (`u64`), `order_id` (`u64`).
- `ModifyOrder` (37 bytes, `body_length = 54`, total `60` bytes): `trader_id`
  (`u64`), `order_id` (`u64`), `symbol` (`u32`), `side` (`u8`), `new_price`
  (`i64`), `new_total_quantity` (`u64`).

### Write path

1. Sequencer stamps the command (`sequence`, `timestamp`).
2. Journal encodes the record with CRC-32 and hands all bytes to the OS via
   POSIX `write()` before returning success.
3. Engine processes it. Append failures return `JournalError` and must not
   produce success-shaped responses.

### Durability

- Single append-only file, direct POSIX `write()`, **no `fsync` per order**.
- Optional future group commit: `fsync` every N milliseconds.
- `CommandJournal::sync()` exposes explicit `fsync()` separately so its cost
  can be measured independently of the normal write path.
- This targets **process-crash recovery** after the `write()` handoff. Power
  loss or OS crash may still lose the last few records.
- Replication is out of Tier 1 scope.

### Replay

- Read records sequentially and feed the engine with the stored `sequence` and
  `timestamp`. The engine never reads a clock.
- An incomplete or bad last record sets `truncated_tail = true` and exposes
  `valid_end_offset` for `CommandJournal::truncateToOffset()`. A corrupt record
  in the middle of the file returns `JournalError`.
- `replayIntoEngine()` registers header symbols and replays all valid records
  in order; `hashTrades()` computes an FNV-1a 64-bit hash to check that live
  and replayed trade outputs match.
- Planned recovery verification (Task 21): `kill -9` restart tests confirming
  remaining quantity, queue position, trader ownership, and reserved
  `(TraderId, ClientOrderId)` keys without synthesizing cancels for dropped
  sessions.

## 5. Open questions

- Group-commit interval, if used.
- Future message-family frame limits and write-buffer cap values.
- Whether partitions share one journal file or each have their own (current plan: each their own).
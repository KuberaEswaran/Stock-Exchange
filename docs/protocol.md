# Protocol, Gateway and Journal

The public matching-core C++ headers are located under
`backend/include/stock_exchange/matching_core/`. Implementation files remain
under `backend/src/matching_core/`. Code should include public headers through
paths such as `<stock_exchange/matching_core/order.hpp>`.

> The tested version 1 AddOrder layout below is the current wire baseline. It
> does not carry `TraderId`, so it is not yet the complete Tier 1 identity
> contract. Gateway integration and journal details remain planned. Do not
> change the version 1 bytes until the versioning decision is approved.
> See [Task 16 in the implementation plan](../tasks/plan.md#task-16-decide-and-document-the-traderid-wire-version).

## 1. Wire protocol

- Integers are big-endian. Signed prices use two's-complement `i64`.
- A frame is `[u16 length][u8 message_type][u8 version][u64 sequence][payload]`.
  `length` counts bytes after the two-byte length field, including the message
  header and payload.
- Version 1 uses message types `1` AddOrder, `2` Accepted, and `3` Rejected.
- The eight-byte sequence field is `client_msg_seq` on requests and
  `ref_msg_seq` on responses. Responses echo the request value.
- The sequence value is a correlation token, not an ordering key. The server
  does not validate or enforce it. The current one-order client sends zero.

### AddOrder request

The payload is exactly 29 bytes, in this order:

- `side`: `u8`; `0` is buy and `1` is sell.
- `ticker`: four bytes. Ticker characters are uppercase ASCII `A-Z` or digits
  `0-9`; shorter tickers are padded at the end with NUL bytes (`00`). Client
  input accepts 1-4 ASCII letters or digits and normalizes lowercase to
  uppercase before encoding.
- `price_ticks`: signed `i64`.
- `quantity`: `u64`.
- `client_order_id`: `u64`.

The initial AddOrder message represents a limit order; it has no order-type
field. The two-byte length value is `39` (`00 27`), and the complete frame is
41 bytes. The wire decoder preserves ticker text; a downstream adapter maps it
to a `SymbolId`. Symbol existence is a business rule, not wire syntax. This
avoids requiring the client to share the server's numeric symbol registry, at
the cost of a ticker lookup downstream.

Version 1 does not carry `TraderId`. The client currently keeps a configured
`TraderId`, but does not send it on the wire. Stable order ownership therefore
requires an approved versioned wire change and a backend connection to the
matching engine. The server will trust `TraderId`; this is not authentication.

### Initial responses

- **Accepted** has message type `2` and an empty payload. Its length is `10`
  (`00 0A`), for a 12-byte complete frame. The response type and echoed
  `ref_msg_seq` identify the accepted request; no redundant order ID is sent.
- **Rejected** has message type `3` and a one-byte `reason_code` payload. Its
  length is `11` (`00 0B`), for a 13-byte complete frame.

Rejected response codes are:

- `1`: `MalformedRequest` — invalid frame syntax, unsupported type/version,
  invalid side, or invalid ticker encoding.
- `2`: `UnknownSymbol`.
- `3`: `InvalidPrice`.
- `4`: `InvalidQuantity`.
- `5`: `DuplicateOrder` for the same `(TraderId, ClientOrderId)`.

Codes `2`-`5` describe semantic order rejections, not wire syntax errors.
Version 1 cannot determine this duplicate key from its frame because it omits
`TraderId`. Do not substitute `SessionId` for trader identity.

### Byte examples

Spaces separate bytes; line breaks group fields. This AddOrder vector matches
the client encoder's golden test: buy AAPL, sequence zero, and representative
big-endian price, quantity, and client-order-ID values.

```text
00 27
01 01 00 00 00 00 00 00 00 00
00
41 41 50 4C
08 07 06 05 04 03 02 01
11 12 13 14 15 16 17 18
21 22 23 24 25 26 27 28
```

Accepted response for `ref_msg_seq = 0`:

```text
00 0A
02 01 00 00 00 00 00 00 00 00
```

Rejected response for `ref_msg_seq = 0`, `UnknownSymbol`:

```text
00 0B
03 01 00 00 00 00 00 00 00 00
02
```

### Framing

TCP is a byte stream. One `recv` may return half a message or several messages. The gateway keeps a per-connection read buffer, extracts complete frames by the length prefix, and keeps leftover bytes for the next read.

### Malformed input

- For version 1, the largest inbound message body is 39 bytes. A zero length,
  a length below the 10-byte message header, or a length above 39 is not
  safely recoverable. Send `Rejected{MalformedRequest, ref_msg_seq=0}` and
  close the connection.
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

- Which wire version will carry `TraderId`?
- Exact journal record field order and padding.
- Group-commit interval, if used.
- Future message-family frame limits and write-buffer cap values.
- Whether partitions share one journal file or each have their own (current plan: each their own).
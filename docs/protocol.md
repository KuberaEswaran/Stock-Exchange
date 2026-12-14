# Protocol, Gateway and Journal

The public matching-core C++ headers are located under
`backend/include/stock_exchange/matching_core/`. Implementation files remain
under `backend/src/matching_core/`. Code should include public headers through
paths such as `<stock_exchange/matching_core/order.hpp>`.

> The initial AddOrder wire contract below is fixed for version 1. Gateway,
> journal, and future message-family details remain draft.
> Related: [design.md](design.md).

## 1. Wire protocol

- Integers are little-endian. Signed prices use two's-complement `i64`.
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
field. The two-byte length value is `39` (`27 00`), and the complete frame is
41 bytes. The wire decoder preserves ticker text; a downstream adapter maps it
to a `SymbolId`. Symbol existence is a business rule, not wire syntax. This
avoids requiring the client to share the server's numeric symbol registry, at
the cost of a ticker lookup downstream.

### Initial responses

- **Accepted** has message type `2` and an empty payload. Its length is `10`
  (`0A 00`), for a 12-byte complete frame. The response type and echoed
  `ref_msg_seq` identify the accepted request; no redundant order ID is sent.
- **Rejected** has message type `3` and a one-byte `reason_code` payload. Its
  length is `11` (`0B 00`), for a 13-byte complete frame.

Rejected response codes are:

- `1`: `MalformedRequest` — invalid frame syntax, unsupported type/version,
  invalid side, or invalid ticker encoding.
- `2`: `UnknownSymbol`.
- `3`: `InvalidPrice`.
- `4`: `InvalidQuantity`.
- `5`: `DuplicateOrder` for the same `(SessionId, ClientOrderId)`.

Codes `2`-`5` describe semantic order rejections, not wire syntax errors.

### Byte examples

Spaces separate bytes; line breaks group fields. This AddOrder vector matches
the client encoder's golden test: buy AAPL, sequence zero, and representative
little-endian price, quantity, and client-order-ID values.

```text
27 00
01 01 00 00 00 00 00 00 00 00
00
41 41 50 4C
01 02 03 04 05 06 07 08
18 17 16 15 14 13 12 11
28 27 26 25 24 23 22 21
```

Accepted response for `ref_msg_seq = 0`:

```text
0A 00
02 01 00 00 00 00 00 00 00 00
```

Rejected response for `ref_msg_seq = 0`, `UnknownSymbol`:

```text
0B 00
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
- Accept assigns a `SessionId` from a counter. One connection is one trader (login is out of scope).
- Close produces a `SessionClosed` command (cancel-on-disconnect).
- **Slow client policy:** if the write buffer passes its cap, disconnect that client. The engine never blocks on a slow reader.
- Output events carry a target `SessionId` and are routed to that connection.
- Gateway does no business validation. See the split in [design.md](design.md).

## 3. Sequencer

- One place assigns `SeqNo` and `Timestamp`, when the message is received.
- **`SeqNo` is the ordering key.** Timestamps can tie or step backwards, so they are data only.
- "Earlier order" means lower `SeqNo`, not the trader's own clock.

## 4. Journal

Record layout:

| Field | Size |
|---|---|
| length | u16 |
| seq | u64 |
| timestamp | u64 |
| session | u32 |
| client_msg_seq | u64 |
| msg type | u8 |
| payload | fixed per type |
| crc32 | u32 |

The file header holds a format version and the symbol table, so replay uses the same symbols as the live run.

### Write path

1. Sequencer stamps the command.
2. Journal appends it.
3. Engine processes it. The engine never sees a command that is not journaled.

### Durability

- Single append-only file, buffered writes, **no fsync per order**.
- Optional group commit: fsync every N milliseconds.
- Process crash: data is safe, since `write()` has reached the OS buffer. Power loss or OS crash: the last few records may be lost.
- Per-order fsync cannot sustain 100k orders/sec. Real exchanges get durability from replication, which is out of scope. Document this trade-off in the README.

### Replay

- Read records in order and feed the engine with the stored `seq` and `timestamp`. The engine never reads a clock.
- A half-written tail record fails the length or CRC check and is truncated. A CRC failure in the middle of the file is an ERROR.
- After recovery, append a `SessionClosed` for every session that was open, since all connections died with the process.
- Determinism check: hash of live trades equals hash of replayed trades.

## 5. Open questions

- Exact journal record field order and padding.
- Group-commit interval, if used.
- Future message-family frame limits and write-buffer cap values.
- Whether partitions share one journal file or each have their own (current plan: each their own).
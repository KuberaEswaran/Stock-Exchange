# Design Decisions

## 1. Revise Wire Protocol Version 1 In Place (Task 16)

### Decision
Revise wire protocol **version `1`** in place rather than introducing a
separate version `2`.

The revised v1 contract updates `AddOrder` (adds `trader_id`), updates
`Accepted` (adds `order_id`), expands `Rejected` reason codes for cancel,
modify, and journal failures, and adds `CancelOrder`, `ModifyOrder`,
`Cancelled`, `Modified`, and `TradeReport`. Exact field offsets, sizes, and
byte examples are documented in [docs/protocol.md](protocol.md).

### Why
- This project currently has **no external clients, no deployed servers, and no
  saved production journals** that depend on the earlier v1 bytes.
- Keeping a single version number (`1`) keeps the protocol codecs and tests
  smaller and simpler while the backend request path is still being built.
- Updating both ends (client encoder and backend codecs) together in Tasks
  17–18 avoids carrying superseded v1 decoding logic or golden vectors.

### Trade-offs
- The meaning of "version 1" changes before the first end-to-end release:
  pre-revision 41-byte `AddOrder` frames and 12-byte `Accepted` frames will no
  longer match once Tasks 17–18 land (a 41-byte `AddOrder` will be rejected as
  `MalformedRequest` due to invalid payload length).
- If external consumers or persisted journals existed, this breaking change
  would require bumping to version `2` instead.

### Status
- **Decided and documented** (Task 16).
- **`AddOrder` (`TraderId`), `Accepted` (`OrderId`), and `Rejected` (`1`–`14`)
  codecs implemented** (Tasks 17–18).
- **`CancelOrder`, `ModifyOrder`, `Cancelled`, `Modified`, `TradeReport`, and
  gateway-to-engine wiring remain planned** (Tasks 19–23).

## 2. Trader Identity and Session Routing

### Decision
- Send a trusted `u64` `TraderId` on every request (`AddOrder`, `CancelOrder`,
  `ModifyOrder`). Login/authentication is out of scope for Tier 1.
- Treat `SessionId` strictly as connection-local response routing metadata. It
  is never order identity, ownership, or recovery identity.
- Key client order uniqueness on `(TraderId, ClientOrderId)`. Return the
  engine-generated `OrderId` in `Accepted` so subsequent `CancelOrder` and
  `ModifyOrder` requests reference `OrderId` with `TraderId` ownership checks.
- On `TradeReport`, send each side its own `order_id` and `side` only; do not
  include the counterparty's `trader_id` or `order_id`.

### Why
- Allows a trader to reconnect on a new `SessionId` without losing ownership of
  open orders or risking client-order-ID reuse across restarts.
- Keeps `matching_core` decoupled from TCP sessions and socket lifetimes.

### Trade-offs
- Trusting client-supplied `TraderId` provides ownership modeling and crash
  recovery semantics, not security against spoofing.
- Using `OrderId` in `CancelOrder`/`ModifyOrder` requires `Accepted` to grow
  from an empty payload to 8 bytes (`length` `10` → `18`).

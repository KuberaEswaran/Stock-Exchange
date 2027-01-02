# Mini Stock Exchange

C++23 stock exchange backend. Learning and portfolio project, not production.
Flow: client -> TCP gateway -> sequencer -> journal -> matching engine -> responses.

## Build and test
- Platform: Linux (WSL2). Build: `cmake -S . -B build && cmake --build build`
- Tests: `ctest --test-dir build --output-on-failure` (GoogleTest)
- Benchmarks only in Release builds.

## Tier 1 scope
- Build a C++23 matching engine with crash recovery, plus the order, ownership, journal, replay, and verification rules below.
- Acknowledged changes must survive a process crash. Power-loss durability is not promised.
- Do not document planned behavior as implemented; mark future work explicitly.

## Architecture rules
- All backend source, public headers, and tests live under `backend/`.
- `backend/src/matching_core/` contains pure implementation logic: no I/O, no threads, no logging, no clock calls.
- Public matching-core headers live under `backend/include/stock_exchange/matching_core/`.
- Include public headers with `<stock_exchange/matching_core/...>`; keep implementation files under `backend/src/matching_core/`.
- Engine behaves as a pure function: (state, command, seq, timestamp) -> events.
- The server composes `gateway`, `protocol`, `sequencer`, `journal`, and `matching_core`.
  `protocol` depends on neither the gateway nor `matching_core`;
  `matching_core` never includes anything from other folders.
- Gateway handles TCP framing and extracts complete length-prefixed frames.
  `backend/protocol` validates message syntax (length, type, version, enum ranges).
  Engine validates semantics (symbol, quantity, price, duplicate id, open order).
- Current implementation status: Tier 1 end-to-end path is implemented
  (`stock_exchange_client` + `stock_exchange_server`, all revised v1 codecs,
  `Sequencer`, `CommandJournal`, crash recovery, `ExchangePipeline`,
  `SessionRouter`, `ExchangeServer`, and `Gateway` outbound write buffer).
  Trades for disconnected traders are recorded in state and journal; live
  `TradeReport` delivery is skipped while offline. Load benchmarks (Task 24)
  and README updates (Task 25) remain pending.
- Journal stores well-formed commands only. Malformed frames are never journaled.
- Record each command's arrival time once in the journal. Matching never reads a clock; replay must produce the same trades.

## Domain rules
- Prices are integer ticks (`int64_t`). Never use floating point for price.
- Priority is price first, then sequence number. Timestamps are data, never ordering keys.
- Trades execute at the resting order's price.
- `TraderId` is sent by the client and trusted; login/authentication is out of scope.
- `SessionId` identifies only the current connection and routes responses. It is not ownership or order identity.
- Orders are keyed by `(TraderId, ClientOrderId)`. Only the owning trader may modify or cancel an order.
- An order ID is unique per trader. Never reuse the `(TraderId, ClientOrderId)` pair, including after restart.
- After reconnect, associate the new `SessionId` with the same `TraderId`.
- A modify quantity is the new total quantity. Reject it if it is not greater than the filled quantity.
- Reducing quantity keeps queue position. Increasing quantity or changing price loses queue position. Side and symbol cannot change.
- A modify that crosses the book matches immediately at the resting order's price.
- For each accepted order, current total quantity equals filled quantity plus open quantity plus cancelled quantity.
- Send each trade report to both the buyer and the seller.

## Persistence and recovery
- Journal `TraderId` with every command. Persist and recover used order IDs so they are never reused.
- Hand each journal record to the OS with `write()` before responding. Acknowledged changes survive a process crash; power loss is not promised.
- Measure `fsync` cost separately. Do not imply per-order `fsync` durability.
- Recovery preserves remaining quantity, queue position, ownership, and used order IDs.

## Verification
- Use GoogleTest for every rule, including every rejection case.
- Differential-test the matching engine against a simple reference matcher using fixed seeds.
- Add `kill -9` recovery and retry tests.
- Use ThreadSanitizer for threaded code.
- Report p50, p99, and p99.9 latency and throughput. The target is at least 100,000 orders per second.
- Include hardware, workload, and durability mode with benchmark results.

## Working order
1. Order-book tests.
2. Matching and rejection behavior.
3. Reference matcher and quantity reconciliation.
4. Journal and replay.
5. Crash recovery.
6. End-to-end gateway.
7. Load tests.
8. README.

## Keep out of scope for Tier 1
- Login/authentication, databases, account ledgers, settlement, risk checks, and UI.
- Snapshots, replication, memory pools, symbol sharding until benchmarks justify it, automatic failure shrinking, and a replay inspector.

## Code style
- Use `enum class`, `using` aliases for domain types, and `std::span`/`std::string_view` over raw pointers.
- No raw `new`/`delete`. No exceptions in the matching hot path.
- Do not optimize without a benchmark number.
- One function, one job: keep coordinator functions short and split distinct steps into small single-purpose helpers.
- Prefer plain, readable `if/else` logic over templates or premature abstractions when simpler.
- Use plain, meaningful names without unexplained jargon (e.g., `executeTrade` over `executeFill`, `traded_quantity` over `fill_quantity`, `waiting_order` over `resting`).
- In `.cpp` files, start every function with a `/* ... */` comment **inside** the opening `{` explaining what it does (not above the signature). Match comment length to function size: 1 line for short/single-line functions, 2 lines for multi-step functions.
- Inside multi-step functions, add numbered `// 1. ...`, `// 2. ...` comments grouped by phase (e.g., `// Validation`).
- In `.hpp` files, comment only what is non-obvious (invariants, rules, edge cases, or jargon); skip comments that just restate the name. Keep any variable/alias comment to 1 line.

## How to help
- Explain first and give small code steps.
- When planning or explaining code, state concretely what already exists, who calls it, which exact files/functions change, and the flow in plain English (avoid abstract plans).
- Prioritize correctness before optimization.
- Never claim something works unless a test or run shows it.

## Change-friendly workflow
- Treat this file, its content, the folder structure, plans, architecture, and implementation as changeable.
- The current instructions and project content are a starting draft, not final or permanent.
- The user may replace, rewrite, remove, or extend any project guidance at any time.
- Do not preserve existing guidance when the user explicitly changes it.
- Before each task, inspect the current repository and follow the latest code and documentation.
- When requirements change, update affected instructions, tests, and documentation together.

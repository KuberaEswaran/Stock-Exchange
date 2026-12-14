# Mini Stock Exchange

C++23 stock exchange backend. Learning and portfolio project, not production.
Flow: client -> TCP gateway -> sequencer -> journal -> matching engine -> responses.

## Build and test
- Platform: Linux (WSL2). Build: `cmake -S . -B build && cmake --build build`
- Tests: `ctest --test-dir build --output-on-failure` (GoogleTest)
- Benchmarks only in Release builds.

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
- Journal stores well-formed commands only. Malformed frames are never journaled.

## Domain rules
- Prices are integer ticks (`int64_t`). Never use floating point for price.
- Priority is price first, then sequence number. Timestamps are data, never ordering keys.
- Trades execute at the resting order's price.
- Orders are keyed by (SessionId, ClientOrderId). Ownership is structural.

## Code style
- Use `enum class`, `using` aliases for domain types, and `std::span`/`std::string_view` over raw pointers.
- No raw `new`/`delete`. No exceptions in the matching hot path.
- Do not optimize without a benchmark number.

## Keep out of scope
Auth, risk checks, settlement, replication, databases.

## Change-friendly workflow
- Treat this file, its content, the folder structure, plans, architecture, and implementation as changeable.
- The current instructions and project content are a starting draft, not final or permanent.
- The user may replace, rewrite, remove, or extend any project guidance at any time.
- Do not preserve existing guidance when the user explicitly changes it.
- Before each task, inspect the current repository and follow the latest code and documentation.
- When requirements change, update affected instructions, tests, and documentation together.

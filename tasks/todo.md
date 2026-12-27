# Client Request and Backend Response Path

- [x] Task 1: Add `OrderInputReader::getInput`.
- [x] Task 2: Add `BinaryFrameEncoder::encode`.
- [x] Task 3: Introduce `ClientOrderPipeline`.
- [x] Task 4: Make `main` a composition root.
- [x] Task 5: Move client files into responsibility packages.
- [x] Task 6: Add simple TCP client types.
- [x] Task 7: Implement connection and lifecycle.
- [x] Task 8: Implement communication methods.
- [x] Task 9: Wire the client application.

- [x] Task 10: Define the initial wire contract.
- [x] Task 11: Implement pure protocol codecs.

## Completed foundations

- [x] Gateway accepts TCP connections and assigns `SessionId` for routing.
- [x] Gateway extracts complete frames across fragmented and coalesced reads.
- [x] Matching state reserves `(TraderId, ClientOrderId)` in memory and
  generates engine `OrderId` values.
- [x] Matching-engine removal checks that the caller owns the active order.
- [x] Client config stores a `TraderId`; it is not on the wire yet.
- [x] Protocol documentation states that `SessionId` is routing-only and that
  version 1 does not carry the `TraderId` required for stable ownership.

These foundations do not implement matching, persistent identity, replay, or
the end-to-end request path.

## Remaining backend work

- [x] Task 12: Complete order-book behavior and tests.
- [x] Task 13: Implement AddOrder matching and semantic rejections.
- [ ] Task 14: Implement cancel, modify, and quantity reconciliation.
- [ ] Task 15: Add a fixed-seed reference matcher and differential tests.
- [ ] Task 16: Decide and document the versioned TraderId wire contract; the
  current version 1 identity gap and stale ownership rules are documented.
- [ ] Task 17: Encode configured TraderId on the client.
- [ ] Task 18: Decode TraderId in the backend wire request.
- [ ] Task 19: Add the sequencer; capture arrival time once.
- [ ] Task 20: Add the command journal and deterministic replay.
- [ ] Task 21: Implement process-crash recovery and retry verification.
- [ ] Task 22: Map decoded requests into the backend pipeline.
- [ ] Task 23: Complete response routing and end-to-end behavior.
- [ ] Task 24: Add load tests and report benchmark results.
- [ ] Task 25: Update the README with verified behavior.

## Checkpoint: Matching correctness

- [ ] Order-book, matching, reject, modify/cancel, reference matcher, and
  quantity-reconciliation tests pass.

## Checkpoint: Persistence and recovery

- [ ] Journal replay matches live output.
- [ ] Process-kill recovery and retry tests pass.

## Checkpoint: End-to-end and performance

- [ ] Gateway routes requests and responses using TraderId for ownership and
  SessionId for response routing only.
- [ ] Full tests pass and benchmark results include hardware, workload, build
  type, and durability mode.
- [ ] README reports only verified behavior.

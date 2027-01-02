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
- [x] Client config stores a `TraderId` and sends it on revised v1 `AddOrder`.
- [x] Protocol documentation states that `SessionId` is routing-only and
  separates implemented revised v1 codecs (`AddOrder`, `Accepted`, `Rejected`)
  from planned cancel/modify/trade codecs.

These foundations do not implement persistent identity, replay, or the
end-to-end request path.

## Remaining backend work

- [x] Task 12: Complete order-book behavior and tests.
- [x] Task 13: Implement AddOrder matching and semantic rejections.
- [x] Task 14: Implement cancel, modify, and quantity reconciliation.
- [x] Task 15: Add a fixed-seed reference matcher and differential tests.
- [x] Task 16: Decide and document the versioned TraderId wire contract
  (revised v1 approved in `docs/protocol.md` and `docs/design.md`).
- [x] Task 17: Encode configured TraderId on the client.
- [x] Task 18: Decode TraderId in the backend wire request and update
  `Accepted`/`Rejected` codecs.
- [x] Task 19: Add the sequencer; capture arrival time once.
- [x] Task 20: Add the command journal and deterministic replay.
- [x] Task 21: Implement process-crash recovery and retry verification.
- [ ] Task 22: Map decoded requests into the backend pipeline.
- [ ] Task 23: Complete response routing and end-to-end behavior.
- [ ] Task 24: Add load tests and report benchmark results.
- [ ] Task 25: Update the README with verified behavior.

## Checkpoint: Matching correctness

- [x] Order-book, matching, reject, modify/cancel, reference matcher, and
  quantity-reconciliation tests pass.

## Checkpoint: Persistence and recovery

- [x] Journal replay matches live output.
- [x] Process-kill recovery and retry tests pass.

## Checkpoint: End-to-end and performance

- [ ] Gateway routes requests and responses using TraderId for ownership and
  SessionId for response routing only.
- [ ] Full tests pass and benchmark results include hardware, workload, build
  type, and durability mode.
- [ ] README reports only verified behavior.

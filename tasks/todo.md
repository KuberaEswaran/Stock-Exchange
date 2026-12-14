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

## Checkpoint: Entry-point refactor

- [x] Pipeline has focused unit coverage.
- [x] Client executable builds.
- [x] Full CTest suite passes.
- [x] `main` contains only dependency wiring and pipeline startup.

## Current state

- [x] `OrderRequest` data type exists.
- [x] `buy` and `sell` side parsing exists.
- [x] `OrderRequest` does not contain networking or encoding logic.
- [x] `ClientOrderPipeline` owns the input-to-encoding application flow.
- [x] `ClientApplication` coordinates the pipeline and TCP transport.
- [x] `client_main.cpp` is limited to composition-root responsibilities.

## Planned client tree

- `application`: orchestration and pipeline classes.
- `cli`: terminal input parsing and the executable entry point.
- `protocol`: order data and binary framing.
- `transport`: one RAII TCP client, configuration, and error values.

## Backend request/response path

- [x] Task 10: Define the initial wire contract.
  - [x] Compare the protocol draft, client encoder vector, and domain types.
  - [x] Decide symbol representation and request sequence behavior.
  - [x] Specify AddOrder request and Accepted/Rejected response layouts.
  - [x] Define malformed-frame behavior separately from semantic rejection.
  - [x] Add byte examples and record the choice, reason, and trade-off.
- [x] Task 11: Implement pure protocol codecs.

## Checkpoint: Wire contract and codec

- [x] Request/response byte vectors match the documented contract.
- [x] Focused protocol tests pass.

- [ ] Task 12: Implement the initial matching-engine command path.
- [ ] Task 13: Add the sequencer.
- [ ] Task 14: Add the command journal.

## Checkpoint: Matching and persistence foundations

- [ ] Matching engine, sequencer, and journal tests pass.
- [ ] Replay output matches live output.

- [ ] Task 15: Implement gateway listener and sessions.
- [ ] Task 16: Map decoded requests to domain commands.
- [ ] Task 17: Complete the AddOrder response path.

## Checkpoint: Backend response path

- [ ] A client request receives an accepted or rejected response.
- [ ] Malformed requests are not journaled.
- [ ] The complete test suite passes.

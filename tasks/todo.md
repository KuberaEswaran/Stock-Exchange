# Client Package Structure and TCP Client

- [x] Task 1: Add `OrderInputReader::getInput`.
- [x] Task 2: Add `BinaryFrameEncoder::encode`.
- [x] Task 3: Introduce `ClientOrderPipeline`.
- [x] Task 4: Make `main` a composition root.
- [x] Task 5: Move client files into responsibility packages.
- [x] Task 6: Add simple TCP client types.
- [x] Task 7: Implement connection and lifecycle.
- [x] Task 8: Implement communication methods.
- [ ] Task 9: Wire the client application.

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
- [x] `client_main.cpp` is limited to composition-root responsibilities.

## Planned client tree

- `application`: orchestration and pipeline classes.
- `cli`: terminal input parsing and the executable entry point.
- `protocol`: order data and binary framing.
- `transport`: one RAII TCP client, configuration, and error values.

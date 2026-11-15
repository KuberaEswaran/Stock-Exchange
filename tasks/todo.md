# Client Order Flow and Entry-Point Refactor

- [x] Task 1: Add `OrderInputReader::getInput`.
- [x] Task 2: Add `BinaryFrameEncoder::encode`.
- [x] Task 3: Introduce `ClientOrderPipeline`.
- [x] Task 4: Make `main` a composition root.
- [ ] Task 5: Add `TcpClient::connect` (future transport phase).
- [ ] Task 6: Add `TcpClient::sendRequest` (future transport phase).
- [ ] Task 7: Add `TcpClient::receiveResponse` (future transport phase).
- [ ] Task 8: Add `ResponsePrinter::printResponse` (future response phase).
- [ ] Task 9: Extend the client pipeline with transport and response stages
      after their contracts are defined.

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

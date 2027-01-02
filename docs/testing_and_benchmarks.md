# Testing and Benchmarks

Tests should consume matching-core public headers from the `backend/include/`
tree, using paths such as `<stock_exchange/matching_core/order.hpp>`.
Implementation files remain under `backend/src/matching_core/`; backend tests
live under `backend/tests/`.

> **Draft. Not final.** Starting point and reference only. Targets and methods will change.
> Related: [design.md](design.md), [protocol.md](protocol.md).

## 1. Testing

| Test | Purpose |
|---|---|
| Unit tests per rule (GoogleTest) | Full fill, partial fill, multi-level match, cancel, both modify cases, market order, every reject, disconnect |
| Differential test | Slow vector-scan reference matcher against the real book on large random order sets |
| Replay test | Live output hash equals replay output hash |
| Gateway fuzz test | Random bytes must never crash. Run under ASan and UBSan |
| Invariant checks | No overfill, no trade outside either limit price, book never crossed after a command |
| Concurrency tests | ThreadSanitizer plus stress test (Phase B only) |

Rules:
- Tests are deterministic: fixed seeds, no sleeps, no wall clock.
- Pass `seq` and `timestamp` to the engine explicitly.
- The reference matcher lives in `tests/reference/`, stays obviously simple, and is never shipped.
- Add a test for `Quantity` overflow in sums and market sweeps.

First test case (hand-simulated):

| Step | Action | Result |
|---|---|---|
| 1 | Sell 10 @ 100 (id 1) | Rests |
| 2 | Sell 5 @ 99 (id 2) | Rests, best ask |
| 3 | Sell 5 @ 100 (id 3) | Rests behind id 1 |
| 4 | Buy 12 @ 100 (id 4) | Trade with id 2: 5 @ 99. Trade with id 1: 7 @ 100 |

Remaining: id 1 (3) then id 3 (5) at 100. Buy side empty.

## 2. Benchmarks

### Method

- Release build only. Record CPU, cores, RAM, OS and compiler version with every result.
- Two levels: engine only (no network), then end to end over TCP.
- **Open-loop load:** send on a fixed schedule and measure latency from the *scheduled* send time. A closed loop that waits for each reply hides queueing delay (coordinated omission).
- Warm up first, then measure. Report the run length.
- Report p50, p99, p99.9, max and throughput using HdrHistogram. Never report only the average.

### Target

At least 100,000 orders per second sustained, with latency numbers.

### Optimization loop

1. Measure. 2. Profile. 3. Change one thing. 4. Measure again.

No optimization without a benchmark number. Candidates only after a profile points at them: flat-array book, memory pools, core pinning.

### Results table (verified Release baseline)

Environment:
- **Date:** 2027-01-02
- **Build:** `Release` (`cmake -S . -B /tmp/stock_exchange_release -DCMAKE_BUILD_TYPE=Release && cmake --build /tmp/stock_exchange_release --target exchange_benchmark -j4`)
- **CPU:** 12th Gen Intel(R) Core(TM) i5-12500H (16 logical CPUs)
- **RAM:** 7.6 GiB (WSL2)
- **OS:** `Linux 6.18.33.2-microsoft-standard-WSL2`
- **Compiler:** `c++ (Ubuntu 15.2.0-16ubuntu1) 15.2.0`
- **Workload:** 10,000 warmup orders then 100,000 alternating buy/sell limit orders on symbol `1` (`AAPL`), prices `98..102`, qty `5`, 10 traders; `journal_only` ran 1,000 records on `/tmp`.

| Date | Build | Level | Durability | Orders/sec | p50 | p99 | p99.9 | max | Notes |
|---|---|---|---|---:|---:|---:|---:|---:|---|
| 2027-01-02 | Release | `engine_only` | none (RAM) | 1,272,902 | 331 ns | 2,821 ns | 17,488 ns | 10.42 ms | In-memory matching only |
| 2027-01-02 | Release | `full_pipeline` | `write()` (no `fsync`) | 403,249 | 1,938 ns | 4,790 ns | 35,034 ns | 12.64 ms | Decode + stamp + journal + match + encode |
| 2027-01-02 | Release | `journal_only` | `write()` + `fsync()` | 607,287 | 1,507 ns | 2,855 ns | 17,417 ns | 54.82 us | 1,000 records on WSL2 `/tmp` |

> **Limitations:** These are single-threaded closed-loop measurements sorted with
> `std::sort` (not open-loop HdrHistogram TCP load). WSL2 `/tmp` does not reflect
> bare-metal SSD/NVMe `fsync()` latency, so do not extrapolate `journal_only`
> `fsync()` numbers to physical-disk durability. Max spikes (~10–13 ms) reflect
> occasional container/allocator/OS pauses during 100k-order runs.

Reproduce:

```bash
cmake -S . -B /tmp/stock_exchange_release -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/stock_exchange_release --target exchange_benchmark -j"$(nproc)"
/tmp/stock_exchange_release/backend/exchange_benchmark
```

## 3. Sanitizers

- ASan and UBSan on all unit, differential and fuzz tests.
- TSan on concurrency tests.
- Presets: `asan`, `tsan`. Never benchmark a sanitizer build.
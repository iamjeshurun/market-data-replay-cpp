# market-data-replay-cpp

A C++20 engine that rebuilds a Bybit BTCUSDT order book from the exchange's raw snapshot/delta archive, detects gaps and reordering, and refuses to publish anything from a book it can no longer trust. Prices and sizes are exact 10⁻⁸ fixed-point values, and every result is checked against a separately written Python reference.

## The decision

**A book that has missed a message is marked unreliable, and downstream features refuse it until it recovers from a snapshot or a checkpoint whose checksum verifies.** Order-flow imbalance (OFI) windows are held until the next message has been checked, because a missing message is only detectable once the one after it arrives.

- **Rejected alternative:** a naive book that applies every message it receives.
- **Why:** on the gap fixture the naive book published 2 wrong OFI values. The protected book flagged 21 windows and published 0 wrong values. Every window the naive book got wrong was among the flagged ones.
- **Cost:** flagged windows produce no value; here, 21 of 301.

## Results (December 11, 2026)

- **Correctness against an independent reference (M1):** on the first 200,000 messages of 2025-10-01, the C++ and Python checksums were identical at all 7,001 compared boundaries (every one of the first 5,000 messages, then every 100th).
- **Gaps and reordering (M2):** across three fixtures (a dropped message, a swapped pair, a duplicate), the book was unreliable exactly over the affected range, recovered at the next snapshot, and ended with the same checksum as a clean replay. The duplicate was ignored without marking the book unreliable.
- **Downstream effect (M3):** see the decision above, and [reports/ofi_gap.md](reports/ofi_gap.md).
- **Tree vs flat-array book (M4; [reports/bench.md](reports/bench.md)):** `BasicBook<Side>` shares one sequencing state machine across `Book` (`std::map` per side) and `ArrayBook` (2 × 2¹⁸ `int64` slots at a 0.1 tick, 26,214 USD range per side).
  - **Property check ([reports/m4-property.txt](reports/m4-property.txt)):** both structures produced identical statuses, states, and checksums across all 212,002 messages (clean, gap, swap, duplicate fixtures plus the 200k prefix).
  - **Benchmark (200,000 real messages, 10 alternating runs, 1 pinned CPU on Docker Desktop for Mac, `steady_clock` overhead included):**

| book | delta apply p50 ns (mean ± sd) | p99 ns | snapshot msg | checkpoint snapshot+restore | memory | throughput (Google Benchmark, mean of 5) |
|---|---|---|---|---|---|---|
| `Book` (`std::map`) | 1300 ± 16 | 26162 ± 1687 | 90 µs | 53 µs | 19 KiB | 0.22 M msg/s |
| `ArrayBook` (flat array) | 183 ± 20 | 12558 ± 8725 | 80 µs | 177 µs | 4096 KiB | 6.11 M msg/s |

  `ArrayBook` is ~7× faster per delta at p50 (~2× at p99) at ~200× the memory, while checkpoint recovery is slower (`177 µs` vs `53 µs`) because restore clears and rebuilds 2 × 2 MiB of slots. A price off the 0.1 tick or outside the fixed 26,214 USD window throws.
- GoogleTest: 10 of 10 pass (including 50 randomized streams and cross-structure checkpoint round trips). CI builds and runs the unit tests on Linux.

These are fixture results on one archive day (and Docker Desktop for Mac timings, not bare-metal Linux with isolated cores). They are not a claim about live trading. Full log of what was verified, and how: [STATUS.md](STATUS.md). Milestones: [SPEC.md](SPEC.md).

## Run it

Needs Docker and Python 3. The raw archive (169 MB) is not committed. Download it from the URL in [data/MANIFEST](data/MANIFEST) into `data/raw/` and check its SHA-256 against the manifest.

```bash
make m1   # build and test in Docker (gcc 14, CMake, GoogleTest), C++ replay vs Python reference
make m2   # gap, swap and duplicate fixtures
make m3   # OFI on the gap fixture, protected vs naive -> reports/ofi_gap.md
make m4   # property checks + std::map vs flat-array benchmark -> reports/bench.md
```

## Not done yet

- M1 and M4 cover a 200,000-message prefix, not the full day.
- Bare-metal Linux benchmarking on isolated cores and measuring the memory/range crossover point for wider windows or finer ticks.

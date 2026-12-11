# Market-data replay engine (C++, new) — target résumés: SWE, Finance/Quant (shared)

## One-line pitch
Rebuilds an order book from a versioned real feed, detects gaps and reordering, recovers only from verified checkpoints, and is benchmarked from a clean environment.

## Stack (fixed, no substitutions)
C++20, CMake, GoogleTest, Google Benchmark, Linux. Python 3.12 for reference replay and analysis.

## Data
- Bybit BTCUSDT linear perpetual 200-level snapshot/delta ZIPs for October 2025. Split days 1–14 development, 15–21 validation, 22–31 locked test. Record UTC date, URL, raw hash, event count, times and invalid intervals. Day one needs only the first development archive.
- Files are versioned in `data/MANIFEST` with SHA-256; never edit a recorded file.
- Normalized message: `{type, update_id, cross_seq, exchange_timestamp, capture_index, bids[], asks[]}; retain whole messages, price/size precision and original timestamp units. Apply snapshot resets and deltas atomically. Test known drops using capture indices, and avoid assuming exchange identifiers increment by one.`.

## Interfaces
- `Book::apply(const Msg&) -> Status` (ok | gap | out_of_order)
- `Book::checksum()`, `Book::snapshot()`, `Book::restore(Snapshot)`
- Book state: `valid` | `unreliable`. Downstream features must refuse an unreliable book.
- CLI: `replay --feed <file> --snapshots <file> --book map|array --report out.json`

## Milestones
- **M1: book matches independent reference replay.** Seed both implementations with the archive snapshot. Compare C++ with a separately implemented Python fold at identical message boundaries.
  Done when: `make m1` passes.
- **M2: gaps and reordering.** On fixtures with injected gaps and swaps, the book is marked unreliable and resumes only from a verified checkpoint or snapshot.
  Done when: `make m2` passes.
- **M3: downstream effect.** Compute order-flow imbalance; show the value is flagged while the book is unreliable and what an unprotected version would have produced.
  Done when: `make m3` writes `reports/ofi_gap.md`.
- **M4 (L3): two book structures.** Tree (`std::map` per side) vs price-indexed flat array. A property test checks both give identical books on every fixture. Benchmark on identical bursts: p50/p99 ns per message, memory, checkpoint recovery time, and variance across 10 runs with pinned CPU.
  Done when: `make m4` writes `reports/bench.md`.

## Optional quant-research extension
Write `PREREG.md` with one hypothesis about order-flow imbalance and the next midprice move before touching the holdout sessions. Compare against a simple baseline on the ten locked UTC days after development and validation and report uncertainty across sessions.

## Out of scope
Live trading, order entry, FPGA/kernel bypass.

## Interview story
- **Decision to test:** select the book representation after measuring its latency/memory crossover.
- **Alternative rejected:** a tree-based book.
- **Failure that changed my mind:** p99 latency on bursts with the tree.
- **Where it breaks:** wide price ranges blow up the array's memory; show the crossover point.

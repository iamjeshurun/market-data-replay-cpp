# Market-data replay · status

## M1 · book matches an independent reference replay: done on a 200,000-message prefix (December 11, 2026)

- **Data:** 2025-10-01_BTCUSDT_ob200.data.zip (development day 1), downloaded from the URL in data/MANIFEST. sha256 e39a6115…, 169,110,931 bytes; 863,257 messages, 2 snapshots; ts 1759276800043 to 1759363200043. Invalid intervals have not been assessed yet (M2).
- **C++:** C++20 `Book` (std::map per side) with exact 10^-8 fixed-point prices and sizes parsed from the decimal strings. Snapshots reset both sides; a delta sets a level, or removes it at size 0. The checksum is FNV-1a 64 over a canonical book text. 3 GoogleTest tests. Built in Docker (gcc 14, CMake, GoogleTest 1.15.2).
- **Reference:** reference/fold.py is a separate Python implementation (Decimal, plain dicts) that computes the same checksum.

`make m1` passed: the C++ and Python checksums were identical at **all 7,001 compared boundaries**. That is every one of the first 5,000 messages, plus every 100th message (and the last) of the first 200,000. The final book has 200 bid and 200 ask levels. The C++ wall time in reports/m1-cpp.json was measured under `nice` while another benchmark loaded the machine, so it is **not** a performance figure.

Not yet: the full day (the prefix holds only the first of the day's 2 snapshots); gap and reordering detection and the `unreliable` state (M2); `snapshot()`/`restore()`; the flat-array book and benchmarks (M4, held until the machine is idle). The reference runs on Python 3.13; the spec targets 3.12.

## M2 · gaps and reordering: done (December 11, 2026)

- **Rule:** a delta must carry update_id = previous + 1. Every one of the 199,999 deltas in the pinned prefix does; the rule is measured on this archive, not assumed.
  - A lower or equal id is OutOfOrder: stale or duplicate, ignored.
  - A higher id is a Gap: the book becomes **Unreliable** and ignores deltas until a snapshot, or until `restore()` of a checkpoint whose checksum verifies.
  - `snapshot()` refuses to checkpoint an unreliable book.
- **Fixtures** (scripts/fixtures.py, deterministic) are built from the first 3,000 messages: one with message 1000 dropped, one with 1500 and 1501 swapped, and one with 2000 duplicated. The gap and swap files get a recovery snapshot built by an independent Python fold, standing in for the exchange's resend.

`make m2` passed. GoogleTest: 7/7.
- **Gap:** unreliable for exactly messages 1000–1199, valid again at the snapshot, final checksum equal to the clean replay.
- **Swap:** unreliable for 1500–1800, recovers, final checksum equal to clean.
- **Duplicate:** 1 out-of-order message ignored, never unreliable, checksum equal to clean.

CI (.github/workflows/ci.yml) builds and runs the unit tests on Linux. The archive-based checks run locally.

## M3 · downstream effect: done (December 11, 2026)

`make m3` writes reports/ofi_gap.md. It computes top-of-book order-flow imbalance per 1 s of exchange time on the gap fixture (message 1000 dropped, snapshot after 1200), using a protected book and a naive book that applies everything, and compares both with the clean replay.
- **Naive:** publishes all 301 windows. 2 are wrong (max error 0.015 BTC, total 0.030 BTC).
- **Protected:** flags 21 windows and publishes **0** wrong values. Every window the naive book got wrong is among the flagged ones.

Two findings shaped the protection:
1. A missing message is only detectable when the next one arrives, and it can belong to the previous window. An earlier version published that window, which was wrong. Each window is now held until the next message has been checked.
2. The first step after recovery compares against a stale previous best, so its window is flagged too.

The errors are small here because the fixture drops one message in a 3,000-message stretch; a longer or busier gap would differ. This is not a quantitative claim about live trading.

# Market-data replay · status

## M1 · book matches an independent reference replay: done on a 200,000-message prefix (December 11, 2026)

- **Data:** 2025-10-01_BTCUSDT_ob200.data.zip (development day 1), downloaded from the URL in data/MANIFEST. sha256 e39a6115…, 169,110,931 bytes; 863,257 messages, 2 snapshots; ts 1759276800043 to 1759363200043. Invalid intervals have not been assessed yet (M2).
- **C++:** C++20 `Book` (std::map per side) with exact 10^-8 fixed-point prices and sizes parsed from the decimal strings. Snapshots reset both sides; a delta sets a level, or removes it at size 0. The checksum is FNV-1a 64 over a canonical book text. 3 GoogleTest tests. Built in Docker (gcc 14, CMake, GoogleTest 1.15.2).
- **Reference:** reference/fold.py is a separate Python implementation (Decimal, plain dicts) that computes the same checksum.

`make m1` passed: the C++ and Python checksums were identical at **all 7,001 compared boundaries**. That is every one of the first 5,000 messages, plus every 100th message (and the last) of the first 200,000. The final book has 200 bid and 200 ask levels. The C++ wall time in reports/m1-cpp.json was measured under `nice` while another benchmark loaded the machine, so it is **not** a performance figure.

Not yet: the full day (the prefix holds only the first of the day's 2 snapshots); gap and reordering detection and the `unreliable` state (M2); `snapshot()`/`restore()`; the flat-array book and benchmarks (M4, held until the machine is idle). The reference runs on Python 3.13; the spec targets 3.12.

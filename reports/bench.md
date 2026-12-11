# M4: tree vs flat-array book

200,000 real messages (first 200k of the pinned 2025-10-01 archive), 10 runs alternating order,
container pinned to one CPU (--cpuset-cpus) on Docker Desktop for Mac. VM load at end: 1.27 1.44 1.26.

| book | delta apply p50 ns (mean ± sd over 10 runs) | p99 ns | snapshot message | checkpoint snapshot+restore (median) | structure memory |
|---|---|---|---|---|---|
| map | 1300 ± 16 | 26162 ± 1687 | 90 µs | 53 µs | 19 KiB |
| array | 183 ± 20 | 12558 ± 8725 | 80 µs | 177 µs | 4096 KiB |

Throughput (Google Benchmark, mean of 5): map 0.22 M msg/s, array 6.11 M msg/s.
Both structures reached the same final checksum in every run: True. Property check: see reports/m4-property.txt.

The array uses 2 × 2^18 slots (26,214 USD of range per side at a 0.1 tick); a price outside the window throws.
Timer overhead (steady_clock per message) is included in the per-message numbers. Not a bare-metal Linux result.

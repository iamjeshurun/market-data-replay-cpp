#!/usr/bin/env sh
# M4: (1) property: map and array books identical on every fixture and the 200k-message prefix;
# (2) benchmark on identical bursts, 10 runs, container pinned to one CPU -> reports/bench.md.
set -eu
cd "$(dirname "$0")/.."
[ -f data/work/fixtures/gap.jsonl ] || scripts/m2.sh
docker build -q -t replay-build . >/dev/null
CPU=${CPU:-2}
docker run --rm --cpuset-cpus="$CPU" -v "$PWD":/src replay-build sh -c '
  cmake -S . -B build -DCMAKE_BUILD_TYPE=Release >/dev/null && cmake --build build -j2 >/dev/null &&
  ctest --test-dir build --output-on-failure | tail -3 &&
  ./build/fixtures_property data/work/fixtures/clean.jsonl data/work/fixtures/gap.jsonl data/work/fixtures/swap.jsonl data/work/fixtures/dup.jsonl data/work/prefix.jsonl > reports/m4-property.txt &&
  ./build/bench --percentiles 10 data/work/prefix.jsonl > reports/m4-bench.json &&
  BENCH_FEED=data/work/prefix.jsonl ./build/bench --benchmark_repetitions=5 --benchmark_report_aggregates_only=true --benchmark_format=json > reports/m4-gbench.json 2>/dev/null &&
  cat /proc/loadavg > reports/m4-loadavg.txt'
tail -1 reports/m4-property.txt
python3 -I - <<'PY'
import json, statistics as st
b = json.load(open("reports/m4-bench.json")); g = json.load(open("reports/m4-gbench.json"))
load = open("reports/m4-loadavg.txt").read().split()[:3]
def col(k, f): return [r[k][f] for r in b["runs"]]
rows = []
for k in ("map", "array"):
    p50, p99, rec = col(k, "p50_ns"), col(k, "p99_ns"), col(k, "checkpoint_recovery_median_ns")
    r0 = b["runs"][0][k]
    rows.append(f"| {k} | {st.mean(p50):.0f} ± {st.pstdev(p50):.0f} | {st.mean(p99):.0f} ± {st.pstdev(p99):.0f} | "
                f"{r0['snapshot_msg_ns']/1e3:.0f} µs | {st.median(rec)/1e3:.0f} µs | {r0['structure_bytes']/1024:.0f} KiB |")
same = len({r[k]["checksum"] for r in b["runs"] for k in ("map", "array")}) == 1
thr = {x["name"]: x for x in g["benchmarks"] if x.get("aggregate_name") == "mean"}
md = ["# M4: tree vs flat-array book", "",
      f"{b['messages']:,} real messages (first 200k of the pinned 2025-10-01 archive), 10 runs alternating order,",
      f"container pinned to one CPU (--cpuset-cpus) on Docker Desktop for Mac. VM load at end: {' '.join(load)}.", "",
      "| book | delta apply p50 ns (mean ± sd over 10 runs) | p99 ns | snapshot message | checkpoint snapshot+restore (median) | structure memory |",
      "|---|---|---|---|---|---|", *rows, "",
      f"Throughput (Google Benchmark, mean of 5): map {thr['apply/map_mean']['items_per_second']/1e6:.2f} M msg/s, "
      f"array {thr['apply/array_mean']['items_per_second']/1e6:.2f} M msg/s.",
      f"Both structures reached the same final checksum in every run: {same}. Property check: see reports/m4-property.txt.", "",
      "The array uses 2 × 2^18 slots (26,214 USD of range per side at a 0.1 tick); a price outside the window throws.",
      "Timer overhead (steady_clock per message) is included in the per-message numbers. Not a bare-metal Linux result."]
open("reports/bench.md", "w").write("\n".join(md) + "\n")
print("\n".join(md))
PY

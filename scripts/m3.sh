#!/usr/bin/env sh
# M3: downstream effect of a gap on top-of-book order-flow imbalance (1 s windows of exchange time).
# Protected: windows touched by an unreliable book are flagged (value withheld downstream).
# Naive: applies every message and publishes every window. Both against the clean replay.
set -eu
cd "$(dirname "$0")/.."
[ -f data/work/fixtures/gap.jsonl ] || scripts/m2.sh
docker build -q -t replay-build . >/dev/null
docker run --rm -v "$PWD":/src replay-build sh -c '
  cmake -S . -B build -DCMAKE_BUILD_TYPE=Release >/dev/null && cmake --build build -j2 >/dev/null &&
  F=data/work/fixtures &&
  ./build/replay --feed $F/clean.jsonl --every 1000000 --checksums $F/o.sums --report $F/ofi-clean.json --ofi $F/ofi-clean.csv &&
  ./build/replay --feed $F/gap.jsonl --every 1000000 --checksums $F/o.sums --report $F/ofi-protected.json --ofi $F/ofi-protected.csv &&
  ./build/replay --feed $F/gap.jsonl --every 1000000 --checksums $F/o.sums --report $F/ofi-naive.json --ofi $F/ofi-naive.csv --naive'
python3 -I - <<'PY'
import csv, json, sys
def load(n): return {int(r["window_start_ms"]): r for r in csv.DictReader(open(f"data/work/fixtures/ofi-{n}.csv"))}
clean, prot, naive = load("clean"), load("protected"), load("naive")
scale = 1e8
flagged = sorted(w for w, r in prot.items() if r["flagged"] == "1")
wrong_naive = sorted(w for w in naive if w in clean and naive[w]["ofi"] != clean[w]["ofi"])
wrong_prot_published = [w for w in prot if prot[w]["flagged"] == "0" and w in clean and prot[w]["ofi"] != clean[w]["ofi"]]
err = [abs(int(naive[w]["ofi"]) - int(clean[w]["ofi"])) / scale for w in wrong_naive]
checks = {
    "naive_publishes_wrong_values": len(wrong_naive) > 0,
    "protected_flags_every_wrong_window": set(wrong_naive) <= set(flagged),
    "protected_publishes_no_wrong_value": not wrong_prot_published,
}
lines = ["# M3: order-flow imbalance across a gap", "",
         "Fixture: first 3,000 messages of the pinned 2025-10-01 BTCUSDT archive with message 1000 dropped,",
         "recovered by a snapshot after message 1200 (see reports/m2.json). Top-of-book OFI summed per 1 s of",
         "exchange time, in BTC. Clean = the unmodified replay.", "",
         "| | windows | windows flagged unreliable | published windows that differ from clean |",
         "|---|---:|---:|---:|",
         f"| protected book | {len(prot)} | {len(flagged)} | {len(wrong_prot_published)} |",
         f"| naive book | {len(naive)} | 0 | {len(wrong_naive)} |", "",
         f"Naive error on the windows it got wrong: max {max(err) if err else 0:.3f} BTC, total {sum(err):.3f} BTC.",
         f"Flagged windows: {len(flagged)}; every window the naive book got wrong is among them: {checks['protected_flags_every_wrong_window']}.", ""]
open("reports/ofi_gap.md", "w").write("\n".join(lines))
json.dump({"checks": checks, "flagged_windows": flagged, "naive_wrong_windows": wrong_naive, "naive_abs_error_btc": err,
           "passed": all(checks.values())}, open("reports/m3.json", "w"), indent=2)
print("\n".join(lines)); print(json.dumps(checks))
sys.exit(0 if all(checks.values()) else 1)
PY

#!/usr/bin/env sh
# M2: injected gap, swap and duplicate fixtures from the pinned prefix. The book must mark itself
# unreliable at a gap or swap, stay unreliable until a snapshot, ignore a duplicate, and end with
# the same checksum as the clean replay.
set -eu
cd "$(dirname "$0")/.."
[ -f data/work/prefix.jsonl ] || scripts/m1.sh
python3 -I scripts/fixtures.py data/work/prefix.jsonl data/work/fixtures
docker build -q -t replay-build . >/dev/null
docker run --rm -v "$PWD":/src replay-build sh -c '
  cmake -S . -B build -DCMAKE_BUILD_TYPE=Release >/dev/null && cmake --build build -j2 >/dev/null &&
  ctest --test-dir build --output-on-failure | tail -3 &&
  for f in clean gap swap dup; do ./build/replay --feed data/work/fixtures/$f.jsonl --every 1000000 --checksums data/work/fixtures/$f.sums --report data/work/fixtures/$f.json; done'
python3 -I - <<'PY'
import json, sys
fx = json.load(open("data/work/fixtures/fixtures.json"))
r = {k: json.load(open(f"data/work/fixtures/{k}.json")) for k in ("clean", "gap", "swap", "dup")}
G, S, R, SR = fx["dropped"], fx["swapped"][0], fx["gap_recovery_after"], fx["swap_recovery_after"]
clean = r["clean"]["final_checksum"]
checks = {
    "clean_no_anomalies": r["clean"]["gaps"] == 0 and r["clean"]["out_of_order"] == 0 and r["clean"]["unreliable_messages"] == 0,
    "gap_unreliable_from_drop_until_snapshot": r["gap"]["unreliable_intervals"] == [[G, R - 1]],
    "gap_recovers_to_clean_book": r["gap"]["final_state"] == "valid" and r["gap"]["final_checksum"] == clean,
    "swap_unreliable_until_snapshot": r["swap"]["unreliable_intervals"] == [[S, SR]] and r["swap"]["out_of_order"] >= 1,
    "swap_recovers_to_clean_book": r["swap"]["final_state"] == "valid" and r["swap"]["final_checksum"] == clean,
    "duplicate_ignored": r["dup"]["out_of_order"] == 1 and r["dup"]["unreliable_messages"] == 0 and r["dup"]["final_checksum"] == clean,
}
report = {"fixtures": fx, "runs": r, "checks": checks, "passed": all(checks.values())}
json.dump(report, open("reports/m2.json", "w"), indent=2, sort_keys=True)
print(json.dumps({"passed": report["passed"], "checks": checks,
                  "intervals": {k: r[k]["unreliable_intervals"] for k in r}}, indent=2))
sys.exit(0 if report["passed"] else 1)
PY

#!/usr/bin/env sh
# M1: the C++ book matches the independent Python fold at identical message boundaries on the
# first development archive (2025-10-01). Dense: every message of the first DENSE messages.
# Sparse: every EVERY-th message (and the last) of the first LIMIT messages.
set -eu
cd "$(dirname "$0")/.."
LIMIT=${LIMIT:-200000}; EVERY=${EVERY:-100}; DENSE=${DENSE:-5000}
ZIP=data/raw/2025-10-01_BTCUSDT_ob200.data.zip
[ -f "$ZIP" ] || { echo "missing $ZIP (see data/MANIFEST for URL and sha256)"; exit 2; }
grep -q "$(shasum -a 256 "$ZIP" | cut -d' ' -f1)" data/MANIFEST || { echo "archive hash differs from data/MANIFEST"; exit 2; }
mkdir -p data/work reports
unzip -p "$ZIP" | head -n "$LIMIT" > data/work/prefix.jsonl
docker build -q -t replay-build . >/dev/null
docker run --rm -v "$PWD":/src replay-build sh -c "
  cmake -S . -B build -DCMAKE_BUILD_TYPE=Release >/dev/null && cmake --build build -j2 >/dev/null &&
  ctest --test-dir build --output-on-failure | tail -3 &&
  ./build/replay --feed data/work/prefix.jsonl --limit $DENSE --every 1 --checksums data/work/cpp-dense.txt --report reports/m1-cpp-dense.json &&
  ./build/replay --feed data/work/prefix.jsonl --limit $LIMIT --every $EVERY --checksums data/work/cpp-sparse.txt --report reports/m1-cpp.json"
python3 -I reference/fold.py --feed data/work/prefix.jsonl --limit "$DENSE" --every 1 --out data/work/py-dense.txt
python3 -I reference/fold.py --feed data/work/prefix.jsonl --limit "$LIMIT" --every "$EVERY" --out data/work/py-sparse.txt
python3 -I - "$LIMIT" "$EVERY" "$DENSE" <<'PY'
import json, sys
limit, every, dense = map(int, sys.argv[1:])
def read(p): return [tuple(l.split()) for l in open(p)]
cd, pd, cs, ps = (read(f"data/work/{x}.txt") for x in ("cpp-dense", "py-dense", "cpp-sparse", "py-sparse"))
first_diff = lambda a, b: next((i for i, (x, y) in enumerate(zip(a, b)) if x != y), None)
cpp = json.load(open("reports/m1-cpp.json"))
checks = {
    "dense_all_boundaries_equal": cd == pd and len(cd) == dense,
    "sparse_all_boundaries_equal": cs == ps and len(cs) > 0,
    "messages_replayed": cpp["messages"] == limit,
}
report = {"archive": "2025-10-01_BTCUSDT_ob200.data.zip", "dense_messages": dense, "sparse_messages": limit,
          "sparse_every": every, "boundaries_compared": len(cd) + len(cs), "first_dense_diff": first_diff(cd, pd),
          "first_sparse_diff": first_diff(cs, ps), "cpp": cpp, "checks": checks, "passed": all(checks.values())}
json.dump(report, open("reports/m1.json", "w"), indent=2, sort_keys=True)
print(json.dumps({k: report[k] for k in ("passed", "checks", "boundaries_compared")} | {"final_checksum": cpp["final_checksum"], "levels": [cpp["bid_levels"], cpp["ask_levels"]], "snapshots": cpp["snapshots"]}, indent=2))
sys.exit(0 if report["passed"] else 1)
PY

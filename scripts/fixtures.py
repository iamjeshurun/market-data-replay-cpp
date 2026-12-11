"""Deterministic M2/M3 fixtures from the first N messages of the pinned prefix.

clean.jsonl     the first N messages unchanged
gap.jsonl       message G dropped; a recovery snapshot (the clean book after message R) inserted after R
swap.jsonl      messages S and S+1 swapped; recovery snapshot after R
dup.jsonl       message D repeated once (no recovery needed)
The recovery snapshot stands in for the exchange's resend and is built by an independent fold.
Usage: python -I scripts/fixtures.py data/work/prefix.jsonl data/work/fixtures
"""
import json, sys
from decimal import Decimal
from pathlib import Path

N, G, S, D, R = 3000, 1000, 1500, 2000, 1200


def fold(lines, upto):
    bids, asks, last = {}, {}, None
    for line in lines[: upto + 1]:
        m = json.loads(line)
        if m["type"] == "snapshot":
            bids, asks = {}, {}
        for side, book in (("b", bids), ("a", asks)):
            for p, q in m["data"][side]:
                if Decimal(q) == 0:
                    book.pop(Decimal(p), None)
                else:
                    book[Decimal(p)] = (p, q)
        last = m
    return bids, asks, last


def snapshot_after(lines, r):
    bids, asks, last = fold(lines, r)
    data = {"s": "BTCUSDT", "b": [list(bids[k]) for k in sorted(bids, reverse=True)],
            "a": [list(asks[k]) for k in sorted(asks)], "u": last["data"]["u"], "seq": last["data"]["seq"]}
    return json.dumps({"topic": last["topic"], "type": "snapshot", "ts": last["ts"], "data": data, "cts": last["cts"]},
                      separators=(",", ":")) + "\n"


def main():
    src, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    lines = []
    with src.open() as f:
        for _, line in zip(range(N), f):
            lines.append(line)
    recovery = snapshot_after(lines, R)
    gap = lines[:G] + lines[G + 1: R + 1] + [recovery] + lines[R + 1:]
    swap = lines[:S] + [lines[S + 1], lines[S]] + lines[S + 2:]
    sr = max(R, S + 300)
    swap = swap[: sr + 1] + [snapshot_after(lines, sr)] + swap[sr + 1:]
    dup = lines[: D + 1] + [lines[D]] + lines[D + 1:]
    for name, body in (("clean", lines), ("gap", gap), ("swap", swap), ("dup", dup)):
        (out / f"{name}.jsonl").write_text("".join(body))
    json.dump({"N": N, "dropped": G, "swapped": [S, S + 1], "duplicated": D, "gap_recovery_after": R,
               "swap_recovery_after": sr}, open(out / "fixtures.json", "w"), indent=1)


if __name__ == "__main__":
    main()

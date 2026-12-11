"""Independent Python reference fold for SPEC-05 M1 (separate code path from the C++ book).

python -I reference/fold.py --feed F --limit N --every K --out sums.txt
Prices and sizes become exact integers via decimal.Decimal * 10^8; checksum is FNV-1a 64 over the
same canonical text as the C++ Book::checksum.
"""
import argparse, json
from decimal import Decimal

SCALE = Decimal(10) ** 8


def fixed(s: str) -> int:
    d = Decimal(s) * SCALE
    if d != d.to_integral_value():
        raise ValueError(f"more than 8 decimals: {s}")
    return int(d)


def checksum(bids: dict, asks: dict) -> int:
    h = 1469598103934665603
    text = "B" + "".join(f"{p}:{q};" for p, q in sorted(bids.items(), reverse=True)) + \
           "|A" + "".join(f"{p}:{q};" for p, q in sorted(asks.items()))
    for byte in text.encode():
        h ^= byte
        h = (h * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--feed", required=True)
    ap.add_argument("--limit", type=int, default=-1)
    ap.add_argument("--every", type=int, default=1)
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    bids, asks, n, last = {}, {}, 0, 0
    with open(a.feed) as feed, open(a.out, "w") as out:
        for line in feed:
            if a.limit >= 0 and n >= a.limit:
                break
            msg = json.loads(line)
            if msg["type"] == "snapshot":
                bids, asks = {}, {}
            for side, book in (("b", bids), ("a", asks)):
                for p, q in msg["data"][side]:
                    p, q = fixed(p), fixed(q)
                    if q == 0:
                        book.pop(p, None)
                    else:
                        book[p] = q
            last = checksum(bids, asks)
            if n % a.every == 0:
                out.write(f"{n} {last}\n")
            n += 1
        if n > 0 and (n - 1) % a.every != 0:
            out.write(f"{n - 1} {last}\n")


if __name__ == "__main__":
    main()

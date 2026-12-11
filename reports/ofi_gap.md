# M3: order-flow imbalance across a gap

Fixture: first 3,000 messages of the pinned 2025-10-01 BTCUSDT archive with message 1000 dropped,
recovered by a snapshot after message 1200 (see reports/m2.json). Top-of-book OFI summed per 1 s of
exchange time, in BTC. Clean = the unmodified replay.

| | windows | windows flagged unreliable | published windows that differ from clean |
|---|---:|---:|---:|
| protected book | 301 | 21 | 0 |
| naive book | 301 | 0 | 2 |

Naive error on the windows it got wrong: max 0.015 BTC, total 0.030 BTC.
Flagged windows: 21; every window the naive book got wrong is among them: True.

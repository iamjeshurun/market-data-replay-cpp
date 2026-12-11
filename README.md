# market-data-replay-cpp

Rebuilds a Bybit BTCUSDT order book from the raw snapshot/delta archive and checks it against an independent Python fold (SPEC.md). Raw archives are pinned by sha256 in `data/MANIFEST` and are not committed; download the URL listed there into `data/raw/`.

```bash
make m1   # Docker (gcc 14, CMake, GoogleTest) build + tests, C++ replay vs Python reference
```

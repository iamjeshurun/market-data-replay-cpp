// M4 benchmark: tree (std::map) vs flat-array book on identical bursts of real messages.
//   bench --percentiles RUNS FEED [N]   per-message apply latency p50/p99 (ns), checkpoint
//                                        snapshot+restore time, structure memory; JSON on stdout
//   bench --benchmark_*                  Google Benchmark throughput (BENCH_FEED env, BENCH_N)
#include <benchmark/benchmark.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "book.hpp"

using namespace replay;

static std::vector<Msg> load(const std::string& path, long long n) {
    std::ifstream in(path);
    std::vector<Msg> out;
    std::string line;
    while ((n < 0 || static_cast<long long>(out.size()) < n) && std::getline(in, line))
        out.push_back(parse_line(line, static_cast<int64_t>(out.size())));
    return out;
}

template <class B>
static void BM_Apply(benchmark::State& state) {
    static std::vector<Msg> msgs = load(std::getenv("BENCH_FEED") ? std::getenv("BENCH_FEED") : "data/work/prefix.jsonl",
                                        std::getenv("BENCH_N") ? std::atoll(std::getenv("BENCH_N")) : 200000);
    for (auto _ : state) {
        B b;
        for (const auto& m : msgs) b.apply(m);
        benchmark::DoNotOptimize(b.best_bid());
    }
    state.SetItemsProcessed(state.iterations() * static_cast<int64_t>(msgs.size()));
}
BENCHMARK(BM_Apply<Book>)->Name("apply/map")->Unit(benchmark::kMillisecond);
BENCHMARK(BM_Apply<ArrayBook>)->Name("apply/array")->Unit(benchmark::kMillisecond);

template <class B>
static std::string one_run(const std::vector<Msg>& msgs) {
    using clock = std::chrono::steady_clock;
    std::vector<int64_t> ns;
    ns.reserve(msgs.size());
    B b;
    for (const auto& m : msgs) {
        auto t = clock::now();
        b.apply(m);
        ns.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - t).count());
    }
    std::vector<int64_t> deltas;  // deltas only: the one snapshot is reported separately
    for (size_t i = 0; i < msgs.size(); ++i) if (msgs[i].type == Msg::Type::Delta) deltas.push_back(ns[i]);
    std::sort(deltas.begin(), deltas.end());
    auto pct = [&](double p) { return deltas[static_cast<size_t>(p * (deltas.size() - 1))]; };
    std::vector<int64_t> rec;
    for (int i = 0; i < 50; ++i) {
        auto t = clock::now();
        auto s = b.snapshot();
        B r;
        r.restore(s);
        rec.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - t).count());
        benchmark::DoNotOptimize(r.best_ask());
    }
    std::sort(rec.begin(), rec.end());
    return "{\"p50_ns\":" + std::to_string(pct(0.50)) + ",\"p99_ns\":" + std::to_string(pct(0.99)) +
           ",\"max_ns\":" + std::to_string(deltas.back()) + ",\"snapshot_msg_ns\":" + std::to_string(ns[0]) +
           ",\"checkpoint_recovery_median_ns\":" + std::to_string(rec[rec.size() / 2]) +
           ",\"structure_bytes\":" + std::to_string(b.memory_bytes()) + ",\"levels\":" + std::to_string(b.bid_levels() + b.ask_levels()) +
           ",\"checksum\":\"" + std::to_string(b.checksum()) + "\"}";
}

int main(int argc, char** argv) {
    if (argc >= 4 && std::string(argv[1]) == "--percentiles") {
        int runs = std::atoi(argv[2]);
        auto msgs = load(argv[3], argc >= 5 ? std::atoll(argv[4]) : -1);
        std::cout << "{\"messages\":" << msgs.size() << ",\"runs\":[";
        for (int r = 0; r < runs; ++r) {  // alternate order so neither structure always runs first
            std::string m, a;
            if (r % 2) { m = one_run<Book>(msgs); a = one_run<ArrayBook>(msgs); }
            else { a = one_run<ArrayBook>(msgs); m = one_run<Book>(msgs); }
            std::cout << (r ? "," : "") << "{\"map\":" << m << ",\"array\":" << a << "}";
        }
        std::cout << "]}\n";
        return 0;
    }
    benchmark::Initialize(&argc, argv);
    benchmark::RunSpecifiedBenchmarks();
    benchmark::Shutdown();
    return 0;
}

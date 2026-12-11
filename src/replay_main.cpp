// replay --feed <jsonl> [--limit N] [--every K] --checksums <out.txt> --report <out.json>
//        [--naive] [--ofi <out.csv> [--window-ms W]]
// Writes "<capture_index> <checksum>" for every K-th message and the last one. With --ofi, writes
// top-of-book order-flow imbalance per window of exchange time; a window is flagged when any of its
// messages was processed while the book was unreliable. --naive applies every message regardless
// of gaps (M3 counterexample).
#include <chrono>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "book.hpp"

int main(int argc, char** argv) {
    std::string feed, sums, report, ofi_path;
    long long limit = -1, every = 1, window_ms = 1000;
    bool naive = false;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { if (i + 1 >= argc) throw std::invalid_argument("missing value for " + a); return argv[++i]; };
        if (a == "--feed") feed = next();
        else if (a == "--limit") limit = std::stoll(next());
        else if (a == "--every") every = std::stoll(next());
        else if (a == "--checksums") sums = next();
        else if (a == "--report") report = next();
        else if (a == "--ofi") ofi_path = next();
        else if (a == "--window-ms") window_ms = std::stoll(next());
        else if (a == "--naive") naive = true;
        else { std::cerr << "unknown argument " << a << "\n"; return 2; }
    }
    std::ifstream in(feed);
    std::ofstream out(sums);
    if (!in || !out) { std::cerr << "cannot open feed or checksum file\n"; return 2; }
    std::ofstream ofi;
    if (!ofi_path.empty()) { ofi.open(ofi_path); ofi << "window_start_ms,ofi,flagged,messages\n"; }
    replay::Book book;
    book.set_naive(naive);
    std::string line;
    long long n = 0, snapshots = 0, gaps = 0, out_of_order = 0, unreliable_msgs = 0;
    std::vector<std::pair<long long, long long>> intervals;  // capture index ranges while unreliable
    uint64_t last = 0;
    long long win = -1, win_msgs = 0;
    __int128 win_ofi = 0;
    bool win_flag = false;
    replay::Level pb{0, 0}, pa{0, 0};
    bool prev_unreliable = false;
    auto flush = [&]() {
        if (ofi && win >= 0) ofi << win << ',' << static_cast<long long>(win_ofi) << ',' << (win_flag ? 1 : 0) << ',' << win_msgs << '\n';
    };
    auto t0 = std::chrono::steady_clock::now();
    while ((limit < 0 || n < limit) && std::getline(in, line)) {
        auto m = replay::parse_line(line, n);
        snapshots += m.type == replay::Msg::Type::Snapshot;
        auto st = book.apply(m);
        gaps += st == replay::Status::Gap;
        out_of_order += st == replay::Status::OutOfOrder;
        bool unreliable = book.state() == replay::State::Unreliable && !naive;
        if (unreliable) {
            ++unreliable_msgs;
            if (intervals.empty() || intervals.back().second != n - 1) intervals.push_back({n, n});
            else intervals.back().second = n;
        }
        last = book.checksum();
        if (n % every == 0) out << n << ' ' << last << '\n';
        if (ofi) {
            long long w = m.exchange_ts / window_ms * window_ms;
            if (w != win) {
                // A missing message is only detectable when the next one arrives, and it may belong
                // to the previous window, so that window is held until this message has been checked.
                if (st == replay::Status::Gap) win_flag = true;
                flush();
                win = w; win_ofi = 0; win_msgs = 0; win_flag = false;
            }
            auto b = book.best_bid(), a = book.best_ask();
            if (pb.price != 0 && pa.price != 0) {
                __int128 e = 0;
                if (b.price >= pb.price) e += b.size;
                if (b.price <= pb.price) e -= pb.size;
                if (a.price <= pa.price) e -= a.size;
                if (a.price >= pa.price) e += pa.size;
                win_ofi += e;
            }
            pb = b; pa = a;
            ++win_msgs;
            // The step out of an unreliable stretch compares against a stale previous best, so its
            // contribution is unknowable too: flag that window as well.
            win_flag = win_flag || unreliable || prev_unreliable;
            prev_unreliable = unreliable;
        }
        ++n;
    }
    flush();
    if (n > 0 && (n - 1) % every != 0) out << (n - 1) << ' ' << last << '\n';
    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::ofstream r(report);
    r << "{\"messages\":" << n << ",\"snapshots\":" << snapshots << ",\"gaps\":" << gaps << ",\"out_of_order\":" << out_of_order
      << ",\"unreliable_messages\":" << unreliable_msgs << ",\"final_state\":\""
      << (book.state() == replay::State::Valid ? "valid" : "unreliable") << "\",\"naive\":" << (naive ? "true" : "false")
      << ",\"unreliable_intervals\":[";
    for (size_t i = 0; i < intervals.size(); ++i) r << (i ? "," : "") << '[' << intervals[i].first << ',' << intervals[i].second << ']';
    r << "],\"bid_levels\":" << book.bid_levels() << ",\"ask_levels\":" << book.ask_levels() << ",\"final_checksum\":\"" << last
      << "\",\"wall_seconds\":" << secs << "}\n";
    return 0;
}

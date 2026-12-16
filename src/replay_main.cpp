// replay --feed <jsonl> [--limit N] [--every K] --checksums <out.txt> [--report <out.json>]
//        [--book map|array] [--naive] [--ofi <out.csv> [--window-ms W]]
// Writes "<capture_index> <checksum>" for every K-th message and the last one. With --ofi, writes
// top-of-book order-flow imbalance per window of exchange time; a window is flagged when any of its
// messages was processed while the book was unreliable or had a non-monotonic exchange timestamp.
// --naive applies every message regardless of gaps (M3 counterexample).
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "book.hpp"

namespace {

struct Options {
    std::string feed;
    std::string sums;
    std::string report;
    std::string ofi_path;
    std::string book_kind = "map";
    long long limit = -1;
    long long every = 1;
    long long window_ms = 1000;
    bool naive = false;
};

template <class BookType>
int run_replay(const Options& opt) {
    std::ifstream in(opt.feed);
    std::ofstream out(opt.sums);
    if (!in || !out) {
        std::cerr << "cannot open feed or checksum file\n";
        return 2;
    }
    std::ofstream ofi;
    if (!opt.ofi_path.empty()) {
        ofi.open(opt.ofi_path);
        if (!ofi) {
            std::cerr << "cannot open ofi output file\n";
            return 2;
        }
        ofi << "window_start_ms,ofi,flagged,messages\n";
    }

    BookType book;
    book.set_naive(opt.naive);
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
        if (ofi && win >= 0) {
            ofi << win << ',' << static_cast<long long>(win_ofi) << ',' << (win_flag ? 1 : 0) << ',' << win_msgs << '\n';
        }
    };

    auto t0 = std::chrono::steady_clock::now();
    while ((opt.limit < 0 || n < opt.limit) && std::getline(in, line)) {
        auto m = replay::parse_line(line, n);
        snapshots += m.type == replay::Msg::Type::Snapshot;
        auto st = book.apply(m);
        gaps += st == replay::Status::Gap;
        out_of_order += st == replay::Status::OutOfOrder;
        bool unreliable = book.state() == replay::State::Unreliable && !opt.naive;
        if (unreliable) {
            ++unreliable_msgs;
            if (intervals.empty() || intervals.back().second != n - 1) intervals.push_back({n, n});
            else intervals.back().second = n;
        }
        last = book.checksum();
        if (n % opt.every == 0) out << n << ' ' << last << '\n';
        if (ofi) {
            if (st == replay::Status::OutOfOrder) {
                // Do not flush or rewind the active window on an ignored stale/duplicate message.
                if (win >= 0) {
                    ++win_msgs;
                    win_flag = win_flag || unreliable || prev_unreliable;
                }
                prev_unreliable = unreliable;
            } else {
                long long w = m.exchange_ts / opt.window_ms * opt.window_ms;
                if (win < 0) {
                    win = w;
                    win_ofi = 0;
                    win_msgs = 0;
                    win_flag = false;
                } else if (w > win) {
                    // A missing message is only detectable when the next one arrives, and it may belong
                    // to the previous window, so that window is held until this message has been checked.
                    if (st == replay::Status::Gap) win_flag = true;
                    flush();
                    win = w;
                    win_ofi = 0;
                    win_msgs = 0;
                    win_flag = false;
                } else if (w < win) {
                    // Non-monotonic timestamp on an accepted/gap message: flag active window without rewinding.
                    win_flag = true;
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
                pb = b;
                pa = a;
                ++win_msgs;
                // The step out of an unreliable stretch compares against a stale previous best, so its
                // contribution is unknowable too: flag that window as well.
                win_flag = win_flag || unreliable || prev_unreliable;
                prev_unreliable = unreliable;
            }
        }
        ++n;
    }
    flush();
    if (n > 0 && (n - 1) % opt.every != 0) out << (n - 1) << ' ' << last << '\n';
    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    if (!opt.report.empty()) {
        std::ofstream r(opt.report);
        if (!r) {
            std::cerr << "cannot open report file\n";
            return 2;
        }
        r << "{\"book\":\"" << opt.book_kind << "\",\"messages\":" << n << ",\"snapshots\":" << snapshots
          << ",\"gaps\":" << gaps << ",\"out_of_order\":" << out_of_order
          << ",\"unreliable_messages\":" << unreliable_msgs << ",\"final_state\":\""
          << (book.state() == replay::State::Valid ? "valid" : "unreliable")
          << "\",\"naive\":" << (opt.naive ? "true" : "false") << ",\"unreliable_intervals\":[";
        for (size_t i = 0; i < intervals.size(); ++i) {
            r << (i ? "," : "") << '[' << intervals[i].first << ',' << intervals[i].second << ']';
        }
        r << "],\"bid_levels\":" << book.bid_levels() << ",\"ask_levels\":" << book.ask_levels()
          << ",\"final_checksum\":\"" << last << "\",\"wall_seconds\":" << secs << "}\n";
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    Options opt;
    try {
        for (int i = 1; i < argc; ++i) {
            std::string a = argv[i];
            auto next = [&]() -> std::string {
                if (i + 1 >= argc) throw std::invalid_argument("missing value for " + a);
                return argv[++i];
            };
            if (a == "--feed") opt.feed = next();
            else if (a == "--limit") opt.limit = std::stoll(next());
            else if (a == "--every") opt.every = std::stoll(next());
            else if (a == "--checksums") opt.sums = next();
            else if (a == "--report") opt.report = next();
            else if (a == "--ofi") opt.ofi_path = next();
            else if (a == "--window-ms") opt.window_ms = std::stoll(next());
            else if (a == "--book") opt.book_kind = next();
            else if (a == "--naive") opt.naive = true;
            else {
                std::cerr << "unknown argument " << a << "\n";
                return 2;
            }
        }
    } catch (const std::exception& e) {
        std::cerr << "invalid argument: " << e.what() << "\n";
        return 2;
    }

    if (opt.every <= 0) {
        std::cerr << "--every must be > 0\n";
        return 2;
    }
    if (opt.window_ms <= 0) {
        std::cerr << "--window-ms must be > 0\n";
        return 2;
    }
    if (opt.book_kind != "map" && opt.book_kind != "array") {
        std::cerr << "unknown --book value: " << opt.book_kind << " (expected map or array)\n";
        return 2;
    }

    if (opt.book_kind == "array") return run_replay<replay::ArrayBook>(opt);
    return run_replay<replay::Book>(opt);
}

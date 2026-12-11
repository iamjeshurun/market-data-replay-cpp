// replay --feed <jsonl> [--limit N] [--every K] --checksums <out.txt> --report <out.json>
// Writes "<capture_index> <checksum>" for every K-th message and the last one.
#include <chrono>
#include <fstream>
#include <iostream>
#include <string>

#include "book.hpp"

int main(int argc, char** argv) {
    std::string feed, sums, report;
    long long limit = -1, every = 1;
    for (int i = 1; i + 1 < argc; i += 2) {
        std::string a = argv[i];
        if (a == "--feed") feed = argv[i + 1];
        else if (a == "--limit") limit = std::stoll(argv[i + 1]);
        else if (a == "--every") every = std::stoll(argv[i + 1]);
        else if (a == "--checksums") sums = argv[i + 1];
        else if (a == "--report") report = argv[i + 1];
        else { std::cerr << "unknown argument " << a << "\n"; return 2; }
    }
    std::ifstream in(feed);
    std::ofstream out(sums);
    if (!in || !out) { std::cerr << "cannot open feed or checksum file\n"; return 2; }
    replay::Book book;
    std::string line;
    long long n = 0, snapshots = 0;
    uint64_t last = 0;
    auto t0 = std::chrono::steady_clock::now();
    while ((limit < 0 || n < limit) && std::getline(in, line)) {
        auto m = replay::parse_line(line, n);
        snapshots += m.type == replay::Msg::Type::Snapshot;
        book.apply(m);
        last = book.checksum();
        if (n % every == 0) out << n << ' ' << last << '\n';
        ++n;
    }
    if (n > 0 && (n - 1) % every != 0) out << (n - 1) << ' ' << last << '\n';
    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::ofstream(report) << "{\"messages\":" << n << ",\"snapshots\":" << snapshots << ",\"bid_levels\":" << book.bid_levels()
                          << ",\"ask_levels\":" << book.ask_levels() << ",\"final_checksum\":\"" << last
                          << "\",\"wall_seconds\":" << secs << "}\n";
    return 0;
}

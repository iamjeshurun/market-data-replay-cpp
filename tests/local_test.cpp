// Standalone zero-dependency unit and end-to-end CLI tests (compiled by `make test-local`).
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <sys/wait.h>
#include <vector>

#include "book.hpp"

using namespace replay;
namespace fs = std::filesystem;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::cerr << "CHECK failed at " << __FILE__ << ":" << __LINE__ << ": " #cond << "\n";  \
            std::exit(1);                                                                          \
        }                                                                                          \
    } while (0)

namespace {

template <class Fn>
void expect_throw_invalid(Fn&& fn) {
    try {
        fn();
        CHECK(false && "expected std::invalid_argument");
    } catch (const std::invalid_argument&) {
    }
}

template <class Fn>
void expect_throw_overflow(Fn&& fn) {
    try {
        fn();
        CHECK(false && "expected std::overflow_error");
    } catch (const std::overflow_error&) {
    }
}

std::string read_file(const fs::path& p) {
    std::ifstream in(p);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

int run_cmd(const std::string& cmd) {
    int rc = std::system(cmd.c_str());
    if (rc == -1) return -1;
    if (WIFEXITED(rc)) return WEXITSTATUS(rc);
    return 128;
}

void test_library_fixes() {
    CHECK(parse_fixed("114013.70") == 11401370000000LL);
    CHECK(parse_fixed("92233720368.54775807") == std::numeric_limits<int64_t>::max());
    CHECK(parse_fixed("-92233720368.54775808") == std::numeric_limits<int64_t>::min());
    expect_throw_invalid([] { (void)parse_fixed(""); });
    expect_throw_invalid([] { (void)parse_fixed("-"); });
    expect_throw_invalid([] { (void)parse_fixed(".5"); });
    expect_throw_invalid([] { (void)parse_fixed("1."); });
    expect_throw_invalid([] { (void)parse_fixed("1.123456789"); });
    expect_throw_invalid([] { (void)parse_fixed("1e5"); });
    expect_throw_overflow([] { (void)parse_fixed("92233720368.54775808"); });
    expect_throw_overflow([] { (void)parse_fixed("-92233720368.54775809"); });
    expect_throw_overflow([] { (void)parse_fixed("999999999999999999999"); });

    const std::string adv = R"({
      "topic" : "escaped\"quote\\and\"data\":{\"u\":999}",
      "meta" : { "u": 999, "seq": 999, "b": [["1.0","1.0"]], "data": {"u": 1} },
      "ts" : 1759276800999 ,
      "data" : {
        "nested" : { "u": 777, "b": [["2.0","3.0"]] },
        "seq" : 42,
        "a" : [ [ "101.5" , "2.25" ] ],
        "u" : 1001,
        "b" : [ [ "101.0" , "4.0" ] ]
      } ,
      "type" : "snapshot"
    })";
    Msg m = parse_line(adv, 0);
    CHECK(m.type == Msg::Type::Snapshot);
    CHECK(m.update_id == 1001 && m.cross_seq == 42);
    CHECK(m.bids.size() == 1 && m.bids[0].price == parse_fixed("101.0"));
    CHECK(m.asks.size() == 1 && m.asks[0].size == parse_fixed("2.25"));
    expect_throw_invalid([] { (void)parse_line(R"({"type":"delta","ts":1,"meta":{"u":1,"seq":1,"b":[],"a":[]}})", 0); });

    // ArraySide::clear() re-basing across > $30,000 shift
    constexpr int64_t T = ArraySide<true>::kTick;
    Book mb;
    ArrayBook ab;
    Msg s1{Msg::Type::Snapshot, 1, 1, 1000, 0, {{100'000 * T, 5}}, {{100'010 * T, 2}}};
    CHECK(mb.apply(s1) == Status::Ok && ab.apply(s1) == Status::Ok);
    CHECK(mb.checksum() == ab.checksum());
    Msg s2{Msg::Type::Snapshot, 10, 10, 2000, 1, {{450'000 * T, 8}, {449'999 * T, 3}}, {{450'005 * T, 4}}};
    CHECK(mb.apply(s2) == Status::Ok && ab.apply(s2) == Status::Ok);
    CHECK(mb.checksum() == ab.checksum());
    Msg d{Msg::Type::Delta, 11, 11, 2100, 2, {{450'001 * T, 9}}, {{450'005 * T, 7}}};
    CHECK(mb.apply(d) == ab.apply(d));
    CHECK(mb.best_bid().price == ab.best_bid().price);
    CHECK(mb.checksum() == ab.checksum());
    std::cout << "[local_test] library checks passed\n";
}

void test_cli(const std::string& replay_bin) {
    fs::path dir = fs::temp_directory_path() / "mdr_local_test_cli";
    fs::remove_all(dir);
    fs::create_directories(dir);

    fs::path feed = dir / "feed.jsonl";
    {
        std::ofstream f(feed);
        // 1. snapshot at ts=1000
        f << R"({"type":"snapshot","ts":1000,"data":{"b":[["100.0","2.0"]],"a":[["100.1","2.0"]],"u":10,"seq":1}})" << '\n';
        // 2. normal delta at ts=2100 (advances win=2000)
        f << R"({"type":"delta","ts":2100,"data":{"b":[["100.0","3.0"]],"a":[],"u":11,"seq":2}})" << '\n';
        // 3. OutOfOrder duplicate at ts=500 (must NOT flush/rewind win=2000)
        f << R"({"type":"delta","ts":500,"data":{"b":[["100.0","9.0"]],"a":[],"u":11,"seq":2}})" << '\n';
        // 4. valid sequential delta (u=12) with regressed exchange_ts=1500 (< win=2000; flags active window without rewinding)
        f << R"({"type":"delta","ts":1500,"data":{"b":[["100.0","4.0"]],"a":[],"u":12,"seq":3}})" << '\n';
        // 5. forward delta at ts=3200 (advances win=3000)
        f << R"({"type":"delta","ts":3200,"data":{"b":[],"a":[["100.1","1.0"]],"u":13,"seq":4}})" << '\n';
    }

    fs::path sums_map = dir / "map.sums", rep_map = dir / "map.json", ofi_map = dir / "map.csv";
    fs::path sums_arr = dir / "arr.sums", rep_arr = dir / "arr.json", ofi_arr = dir / "arr.csv";
    fs::path err_log = dir / "err.txt";

    auto q = [](const fs::path& p) { return "'" + p.string() + "'"; };
    std::string bin = "'" + replay_bin + "'";

    CHECK(run_cmd(bin + " --feed " + q(feed) + " --book map --every 2 --checksums " + q(sums_map) +
                  " --report " + q(rep_map) + " --ofi " + q(ofi_map) + " --window-ms 1000") == 0);
    CHECK(run_cmd(bin + " --feed " + q(feed) + " --book array --every 2 --checksums " + q(sums_arr) +
                  " --report " + q(rep_arr) + " --ofi " + q(ofi_arr) + " --window-ms 1000") == 0);

    CHECK(read_file(sums_map) == read_file(sums_arr));
    CHECK(read_file(ofi_map) == read_file(ofi_arr));

    std::string rmap = read_file(rep_map), rarr = read_file(rep_arr);
    CHECK(rmap.find("\"book\":\"map\"") != std::string::npos);
    CHECK(rarr.find("\"book\":\"array\"") != std::string::npos);
    CHECK(rmap.find("\"out_of_order\":1") != std::string::npos);

    // Check OFI windows: strictly 1000, 2000, 3000 (no duplicate/rewound windows), and 2000 is flagged=1.
    std::string ofi = read_file(ofi_map);
    std::vector<std::string> lines;
    std::istringstream iss(ofi);
    std::string ln;
    while (std::getline(iss, ln)) {
        if (!ln.empty()) lines.push_back(ln);
    }
    CHECK(lines.size() == 4);
    CHECK(lines[0] == "window_start_ms,ofi,flagged,messages");
    CHECK(lines[1].rfind("1000,", 0) == 0);
    CHECK(lines[2].rfind("2000,", 0) == 0 && lines[2].find(",1,") != std::string::npos);
    CHECK(lines[3].rfind("3000,", 0) == 0);

    // CLI error exits (exit 2)
    CHECK(run_cmd(bin + " --feed " + q(feed) + " --every 0 --checksums " + q(sums_map) + " 2>" + q(err_log)) == 2);
    CHECK(read_file(err_log).find("--every must be > 0") != std::string::npos);
    CHECK(run_cmd(bin + " --feed " + q(feed) + " --window-ms 0 --checksums " + q(sums_map) + " 2>" + q(err_log)) == 2);
    CHECK(read_file(err_log).find("--window-ms must be > 0") != std::string::npos);
    CHECK(run_cmd(bin + " --feed " + q(feed) + " --book bogus --checksums " + q(sums_map) + " 2>" + q(err_log)) == 2);
    CHECK(read_file(err_log).find("unknown --book value") != std::string::npos);

    fs::remove_all(dir);
    std::cout << "[local_test] CLI checks passed\n";
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: local_test <replay_binary>\n";
        return 2;
    }
    test_library_fixes();
    test_cli(argv[1]);
    return 0;
}

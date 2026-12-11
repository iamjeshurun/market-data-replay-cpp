#pragma once
// Order book for Bybit linear `orderbook.200` snapshot/delta messages (SPEC-05).
// Prices and sizes are exact fixed-point integers (8 decimal places) parsed from the decimal strings.
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace replay {

constexpr int kScaleDigits = 8;

// Exact decimal string -> integer * 10^8. Throws std::invalid_argument on malformed input or
// more than 8 fractional digits.
int64_t parse_fixed(std::string_view s);

struct Level {
    int64_t price;
    int64_t size;
};

struct Msg {
    enum class Type { Snapshot, Delta } type;
    int64_t update_id = 0;      // data.u
    int64_t cross_seq = 0;      // data.seq
    int64_t exchange_ts = 0;    // ts (ms)
    int64_t capture_index = 0;  // line number in the archive, 0-based
    std::vector<Level> bids, asks;
};

// Parses one archive line. Only the fields above are read; throws std::invalid_argument otherwise.
Msg parse_line(std::string_view line, int64_t capture_index);

enum class Status { Ok, Gap, OutOfOrder };

class Book {
public:
    // M1: snapshots reset both sides; deltas set a level or remove it when size is 0.
    // Gap/out-of-order detection arrives in M2; M1 applies every message in order.
    Status apply(const Msg& m);
    // FNV-1a 64 over the canonical text "B<price>:<size>;...|A<price>:<size>;..." with bids
    // descending and asks ascending, integers in fixed-point units. Python computes the same.
    uint64_t checksum() const;
    size_t bid_levels() const { return bids_.size(); }
    size_t ask_levels() const { return asks_.size(); }
    bool has_snapshot() const { return seeded_; }

private:
    std::map<int64_t, int64_t, std::greater<>> bids_;
    std::map<int64_t, int64_t> asks_;
    bool seeded_ = false;
};

}  // namespace replay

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
enum class State { Valid, Unreliable };

// A verified copy of the book. restore() recomputes the checksum and refuses a mismatch.
struct Snapshot {
    std::vector<Level> bids, asks;
    int64_t update_id = 0, cross_seq = 0;
    uint64_t checksum = 0;
};

class Book {
public:
    // Snapshots reset both sides and make the book Valid. A delta must carry update_id ==
    // previous + 1 (every one of the 199,999 deltas in the pinned 2025-10-01 prefix does):
    //   * update_id <= previous  -> OutOfOrder: stale or duplicate, ignored, state unchanged;
    //   * update_id >  previous+1 -> Gap: at least one message is missing; the book becomes
    //     Unreliable and ignores deltas until a snapshot or a verified restore().
    // In naive mode (M3 counterexample only) every message is applied regardless.
    Status apply(const Msg& m);
    State state() const { return state_; }
    Snapshot snapshot() const;
    // Throws std::invalid_argument if the snapshot's checksum does not match its levels.
    void restore(const Snapshot& s);
    void set_naive(bool naive) { naive_ = naive; }
    // Best bid/ask (price, size); {0,0} when a side is empty.
    Level best_bid() const { return bids_.empty() ? Level{0, 0} : Level{bids_.begin()->first, bids_.begin()->second}; }
    Level best_ask() const { return asks_.empty() ? Level{0, 0} : Level{asks_.begin()->first, asks_.begin()->second}; }
    // FNV-1a 64 over the canonical text "B<price>:<size>;...|A<price>:<size>;..." with bids
    // descending and asks ascending, integers in fixed-point units. Python computes the same.
    uint64_t checksum() const;
    size_t bid_levels() const { return bids_.size(); }
    size_t ask_levels() const { return asks_.size(); }
    bool has_snapshot() const { return seeded_; }

private:
    std::map<int64_t, int64_t, std::greater<>> bids_;
    std::map<int64_t, int64_t> asks_;
    bool seeded_ = false, naive_ = false;
    State state_ = State::Unreliable;
    int64_t last_update_ = 0, last_seq_ = 0;
    void set_levels(const Msg& m);
};

}  // namespace replay

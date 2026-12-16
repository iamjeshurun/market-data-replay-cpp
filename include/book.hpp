#pragma once
// Order book for Bybit linear `orderbook.200` snapshot/delta messages (SPEC-05).
// Prices and sizes are exact fixed-point integers (8 decimal places) parsed from the decimal strings.
// Two side representations share one sequencing state machine (M4):
//   Book      = std::map per side (tree)
//   ArrayBook = flat price-indexed array per side (one slot per tick in a fixed window)
#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace replay {

constexpr int kScaleDigits = 8;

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

Msg parse_line(std::string_view line, int64_t capture_index);

enum class Status { Ok, Gap, OutOfOrder };
enum class State { Valid, Unreliable };

// A verified copy of the book. restore() recomputes the checksum and refuses a mismatch.
struct Snapshot {
    std::vector<Level> bids, asks;
    int64_t update_id = 0, cross_seq = 0;
    uint64_t checksum = 0;
};

// ---- side representations -------------------------------------------------------------------

template <bool Descending>
class MapSide {
public:
    void set(int64_t p, int64_t q) { if (q == 0) m_.erase(p); else m_[p] = q; }
    void clear() { m_.clear(); }
    size_t size() const { return m_.size(); }
    Level best() const { return m_.empty() ? Level{0, 0} : Level{m_.begin()->first, m_.begin()->second}; }
    template <class F> void for_each(F&& f) const { for (const auto& [p, q] : m_) f(p, q); }
    size_t memory_bytes() const { return m_.size() * (sizeof(std::pair<const int64_t, int64_t>) + 4 * sizeof(void*)); }

private:
    std::map<int64_t, int64_t, std::conditional_t<Descending, std::greater<>, std::less<>>> m_;
};

// One slot per tick over a window of kSlots ticks, positioned at the first price seen. A price
// outside the window throws std::out_of_range: memory is fixed, range is not.
template <bool Descending>
class ArraySide {
public:
    static constexpr int64_t kTick = 10'000'000;  // 0.1 USD in 1e-8 units (BTCUSDT linear)
    static constexpr int64_t kSlots = 1 << 18;    // 26,214.4 USD of price range per side
    ArraySide() : q_(kSlots, 0) {}
    void set(int64_t p, int64_t q) {
        if (p % kTick != 0) throw std::invalid_argument("price not on the 0.1 tick");
        if (!based_) { base_ = p / kTick - kSlots / 2; based_ = true; }
        int64_t i = p / kTick - base_;
        if (i < 0 || i >= kSlots) throw std::out_of_range("price outside the array window");
        int64_t& slot = q_[static_cast<size_t>(i)];
        if (q == 0) {
            if (slot == 0) return;
            slot = 0;
            --count_;
            if (i == best_) best_ = scan_from(i);
        } else {
            if (slot == 0) ++count_;
            slot = q;
            if (best_ < 0 || (Descending ? i > best_ : i < best_)) best_ = i;
        }
    }
    void clear() { std::fill(q_.begin(), q_.end(), 0); base_ = 0; count_ = 0; best_ = -1; based_ = false; }
    size_t size() const { return static_cast<size_t>(count_); }
    Level best() const { return best_ < 0 ? Level{0, 0} : Level{(best_ + base_) * kTick, q_[static_cast<size_t>(best_)]}; }
    template <class F> void for_each(F&& f) const {
        int64_t seen = 0;
        for (int64_t i = best_; i >= 0 && i < kSlots && seen < count_; i += Descending ? -1 : 1)
            if (q_[static_cast<size_t>(i)]) { f((i + base_) * kTick, q_[static_cast<size_t>(i)]); ++seen; }
    }
    size_t memory_bytes() const { return q_.size() * sizeof(int64_t); }

private:
    int64_t scan_from(int64_t i) const {
        if (count_ == 0) return -1;
        for (int64_t j = i; j >= 0 && j < kSlots; j += Descending ? -1 : 1)
            if (q_[static_cast<size_t>(j)]) return j;
        return -1;
    }
    std::vector<int64_t> q_;
    int64_t base_ = 0, count_ = 0, best_ = -1;
    bool based_ = false;
};

// ---- book state machine -----------------------------------------------------------------------

template <template <bool> class Side>
class BasicBook {
public:
    // Snapshots reset both sides and make the book Valid. A delta must carry update_id ==
    // previous + 1 (every one of the 199,999 deltas in the pinned 2025-10-01 prefix does):
    //   * update_id <= previous  -> OutOfOrder: stale or duplicate, ignored, state unchanged;
    //   * update_id >  previous+1 -> Gap: the book becomes Unreliable and ignores deltas until a
    //     snapshot or a verified restore().
    // In naive mode (M3 counterexample only) every message is applied regardless.
    Status apply(const Msg& m) {
        if (m.type == Msg::Type::Snapshot) {
            bids_.clear(); asks_.clear();
            seeded_ = true; state_ = State::Valid;
            set_levels(m);
            last_update_ = m.update_id; last_seq_ = m.cross_seq;
            return Status::Ok;
        }
        if (naive_) { set_levels(m); last_update_ = std::max(last_update_, m.update_id); return Status::Ok; }
        if (!seeded_) { state_ = State::Unreliable; return Status::Gap; }
        if (m.update_id <= last_update_) return Status::OutOfOrder;
        if (state_ == State::Unreliable) { last_update_ = m.update_id; return Status::Gap; }
        if (m.update_id != last_update_ + 1) { state_ = State::Unreliable; last_update_ = m.update_id; return Status::Gap; }
        set_levels(m);
        last_update_ = m.update_id; last_seq_ = m.cross_seq;
        return Status::Ok;
    }
    State state() const { return state_; }
    Snapshot snapshot() const {
        if (state_ != State::Valid) throw std::logic_error("refusing to checkpoint an unreliable book");
        Snapshot s;
        bids_.for_each([&](int64_t p, int64_t q) { s.bids.push_back({p, q}); });
        asks_.for_each([&](int64_t p, int64_t q) { s.asks.push_back({p, q}); });
        s.update_id = last_update_; s.cross_seq = last_seq_; s.checksum = checksum();
        return s;
    }
    // Throws std::invalid_argument if the snapshot's checksum does not match its levels.
    void restore(const Snapshot& s) {
        BasicBook candidate;
        for (const auto& l : s.bids) candidate.bids_.set(l.price, l.size);
        for (const auto& l : s.asks) candidate.asks_.set(l.price, l.size);
        if (candidate.checksum() != s.checksum) throw std::invalid_argument("checkpoint checksum mismatch");
        bids_ = std::move(candidate.bids_); asks_ = std::move(candidate.asks_);
        last_update_ = s.update_id; last_seq_ = s.cross_seq;
        seeded_ = true; state_ = State::Valid;
    }
    void set_naive(bool naive) { naive_ = naive; }
    Level best_bid() const { return bids_.best(); }
    Level best_ask() const { return asks_.best(); }
    // FNV-1a 64 over "B<price>:<size>;...|A<price>:<size>;..." (bids descending, asks ascending).
    uint64_t checksum() const {
        uint64_t h = 1469598103934665603ULL;
        auto mix = [&](std::string_view s) { for (unsigned char c : s) { h ^= c; h *= 1099511628211ULL; } };
        auto level = [&](int64_t p, int64_t q) { mix(std::to_string(p)); mix(":"); mix(std::to_string(q)); mix(";"); };
        mix("B"); bids_.for_each(level);
        mix("|A"); asks_.for_each(level);
        return h;
    }
    size_t bid_levels() const { return bids_.size(); }
    size_t ask_levels() const { return asks_.size(); }
    bool has_snapshot() const { return seeded_; }
    size_t memory_bytes() const { return bids_.memory_bytes() + asks_.memory_bytes(); }

private:
    void set_levels(const Msg& m) {
        for (const auto& l : m.bids) bids_.set(l.price, l.size);
        for (const auto& l : m.asks) asks_.set(l.price, l.size);
    }
    Side<true> bids_;
    Side<false> asks_;
    bool seeded_ = false, naive_ = false;
    State state_ = State::Unreliable;
    int64_t last_update_ = 0, last_seq_ = 0;
};

using Book = BasicBook<MapSide>;
using ArrayBook = BasicBook<ArraySide>;

}  // namespace replay

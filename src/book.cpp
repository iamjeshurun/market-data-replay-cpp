#include "book.hpp"

#include <algorithm>
#include <charconv>
#include <stdexcept>

namespace replay {

int64_t parse_fixed(std::string_view s) {
    if (s.empty()) throw std::invalid_argument("empty number");
    bool neg = s.front() == '-';
    if (neg) s.remove_prefix(1);
    int64_t whole = 0, frac = 0;
    int frac_digits = 0;
    size_t dot = s.find('.');
    std::string_view w = s.substr(0, dot), f = dot == std::string_view::npos ? std::string_view{} : s.substr(dot + 1);
    if (w.empty() || f.size() > kScaleDigits) throw std::invalid_argument("bad number");
    for (char c : w) { if (c < '0' || c > '9') throw std::invalid_argument("bad digit"); whole = whole * 10 + (c - '0'); }
    for (char c : f) { if (c < '0' || c > '9') throw std::invalid_argument("bad digit"); frac = frac * 10 + (c - '0'); ++frac_digits; }
    for (; frac_digits < kScaleDigits; ++frac_digits) frac *= 10;
    int64_t v = whole * 100000000LL + frac;
    return neg ? -v : v;
}

namespace {

std::string_view field(std::string_view line, std::string_view key, size_t from = 0) {
    std::string k = "\"" + std::string(key) + "\":";
    size_t p = line.find(k, from);
    if (p == std::string_view::npos) throw std::invalid_argument("missing " + std::string(key));
    return line.substr(p + k.size());
}

int64_t integer(std::string_view v) {
    int64_t out = 0;
    auto [ptr, ec] = std::from_chars(v.data(), v.data() + v.size(), out);
    if (ec != std::errc{}) throw std::invalid_argument("bad integer");
    return out;
}

// Parses [["p","q"],...] starting at v[0]=='['.
std::vector<Level> levels(std::string_view v) {
    std::vector<Level> out;
    if (v.empty() || v.front() != '[') throw std::invalid_argument("bad levels");
    size_t i = 1;
    while (i < v.size() && v[i] != ']') {
        if (v[i] == ',') { ++i; continue; }
        if (v[i] != '[') throw std::invalid_argument("bad level");
        size_t q1 = v.find('"', i), q2 = v.find('"', q1 + 1), q3 = v.find('"', q2 + 1), q4 = v.find('"', q3 + 1);
        size_t close = v.find(']', q4);
        if (q4 == std::string_view::npos || close == std::string_view::npos) throw std::invalid_argument("bad level");
        out.push_back({parse_fixed(v.substr(q1 + 1, q2 - q1 - 1)), parse_fixed(v.substr(q3 + 1, q4 - q3 - 1))});
        i = close + 1;
    }
    return out;
}

}  // namespace

Msg parse_line(std::string_view line, int64_t capture_index) {
    Msg m;
    std::string_view type = field(line, "type");
    if (type.starts_with("\"snapshot\"")) m.type = Msg::Type::Snapshot;
    else if (type.starts_with("\"delta\"")) m.type = Msg::Type::Delta;
    else throw std::invalid_argument("unknown type");
    m.exchange_ts = integer(field(line, "ts"));
    size_t data = line.find("\"data\":");
    if (data == std::string_view::npos) throw std::invalid_argument("missing data");
    m.bids = levels(field(line, "b", data));
    m.asks = levels(field(line, "a", data));
    m.update_id = integer(field(line, "u", data));
    m.cross_seq = integer(field(line, "seq", data));
    m.capture_index = capture_index;
    return m;
}

void Book::set_levels(const Msg& m) {
    for (const auto& l : m.bids) { if (l.size == 0) bids_.erase(l.price); else bids_[l.price] = l.size; }
    for (const auto& l : m.asks) { if (l.size == 0) asks_.erase(l.price); else asks_[l.price] = l.size; }
}

Status Book::apply(const Msg& m) {
    if (m.type == Msg::Type::Snapshot) {
        bids_.clear();
        asks_.clear();
        seeded_ = true;
        state_ = State::Valid;
        set_levels(m);
        last_update_ = m.update_id;
        last_seq_ = m.cross_seq;
        return Status::Ok;
    }
    if (naive_) {
        set_levels(m);
        last_update_ = std::max(last_update_, m.update_id);
        return Status::Ok;
    }
    if (!seeded_) { state_ = State::Unreliable; return Status::Gap; }
    if (m.update_id <= last_update_) return Status::OutOfOrder;
    if (state_ == State::Unreliable) { last_update_ = m.update_id; return Status::Gap; }
    if (m.update_id != last_update_ + 1) { state_ = State::Unreliable; last_update_ = m.update_id; return Status::Gap; }
    set_levels(m);
    last_update_ = m.update_id;
    last_seq_ = m.cross_seq;
    return Status::Ok;
}

Snapshot Book::snapshot() const {
    if (state_ != State::Valid) throw std::logic_error("refusing to checkpoint an unreliable book");
    Snapshot s;
    for (const auto& [p, q] : bids_) s.bids.push_back({p, q});
    for (const auto& [p, q] : asks_) s.asks.push_back({p, q});
    s.update_id = last_update_;
    s.cross_seq = last_seq_;
    s.checksum = checksum();
    return s;
}

void Book::restore(const Snapshot& s) {
    Book candidate;
    for (const auto& l : s.bids) candidate.bids_[l.price] = l.size;
    for (const auto& l : s.asks) candidate.asks_[l.price] = l.size;
    if (candidate.checksum() != s.checksum) throw std::invalid_argument("checkpoint checksum mismatch");
    bids_ = std::move(candidate.bids_);
    asks_ = std::move(candidate.asks_);
    last_update_ = s.update_id;
    last_seq_ = s.cross_seq;
    seeded_ = true;
    state_ = State::Valid;
}

uint64_t Book::checksum() const {
    uint64_t h = 1469598103934665603ULL;
    auto mix = [&](std::string_view s) { for (unsigned char c : s) { h ^= c; h *= 1099511628211ULL; } };
    mix("B");
    for (const auto& [p, q] : bids_) { mix(std::to_string(p)); mix(":"); mix(std::to_string(q)); mix(";"); }
    mix("|A");
    for (const auto& [p, q] : asks_) { mix(std::to_string(p)); mix(":"); mix(std::to_string(q)); mix(";"); }
    return h;
}

}  // namespace replay

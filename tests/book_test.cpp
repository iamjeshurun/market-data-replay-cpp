#include <gtest/gtest.h>

#include <limits>
#include <stdexcept>

#include "book.hpp"

using namespace replay;

TEST(ParseFixed, ExactDecimalScaling) {
    EXPECT_EQ(parse_fixed("114013.70"), 11401370000000LL);
    EXPECT_EQ(parse_fixed("0.001"), 100000LL);
    EXPECT_EQ(parse_fixed("6"), 600000000LL);
    EXPECT_EQ(parse_fixed("-12.34"), -1234000000LL);
    EXPECT_EQ(parse_fixed("92233720368.54775807"), std::numeric_limits<int64_t>::max());
    EXPECT_EQ(parse_fixed("-92233720368.54775808"), std::numeric_limits<int64_t>::min());
    EXPECT_THROW(parse_fixed(""), std::invalid_argument);
    EXPECT_THROW(parse_fixed("-"), std::invalid_argument);
    EXPECT_THROW(parse_fixed(".5"), std::invalid_argument);
    EXPECT_THROW(parse_fixed("1."), std::invalid_argument);
    EXPECT_THROW(parse_fixed("1.123456789"), std::invalid_argument);
    EXPECT_THROW(parse_fixed("1e5"), std::invalid_argument);
    EXPECT_THROW(parse_fixed("92233720368.54775808"), std::overflow_error);
    EXPECT_THROW(parse_fixed("-92233720368.54775809"), std::overflow_error);
    EXPECT_THROW(parse_fixed("999999999999999999999"), std::overflow_error);
}

TEST(ParseLine, ReadsTypeIdsAndLevels) {
    auto m = parse_line(R"({"topic":"orderbook.200.BTCUSDT","type":"delta","ts":1759276800045,"data":{"s":"BTCUSDT","b":[["100.1","2"],["99.9","0"]],"a":[["100.2","1.5"]],"u":11085543,"seq":459034982121},"cts":1759276800043})", 7);
    EXPECT_EQ(m.type, Msg::Type::Delta);
    EXPECT_EQ(m.update_id, 11085543);
    EXPECT_EQ(m.cross_seq, 459034982121);
    EXPECT_EQ(m.exchange_ts, 1759276800045);
    EXPECT_EQ(m.capture_index, 7);
    ASSERT_EQ(m.bids.size(), 2u);
    EXPECT_EQ(m.bids[1].size, 0);
    EXPECT_EQ(m.asks[0].price, parse_fixed("100.2"));
}

TEST(ParseLine, HandlesWhitespaceEscapesAndDecoyKeys) {
    const std::string line = R"({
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
    auto m = parse_line(line, 3);
    EXPECT_EQ(m.type, Msg::Type::Snapshot);
    EXPECT_EQ(m.exchange_ts, 1759276800999LL);
    EXPECT_EQ(m.update_id, 1001);
    EXPECT_EQ(m.cross_seq, 42);
    ASSERT_EQ(m.bids.size(), 1u);
    ASSERT_EQ(m.asks.size(), 1u);
    EXPECT_EQ(m.bids[0].price, parse_fixed("101.0"));
    EXPECT_EQ(m.asks[0].size, parse_fixed("2.25"));

    EXPECT_THROW(parse_line(R"({"type":"delta","ts":1,"data":{"b":[],"a":[],"u":1}})", 0), std::invalid_argument);
    EXPECT_THROW(parse_line(R"({"type":"delta","ts":1,"meta":{"u":1,"seq":1,"b":[],"a":[]}})", 0), std::invalid_argument);
}

TEST(Book, SnapshotResetsAndDeltasSetOrRemove) {
    Book b;
    Msg snap{Msg::Type::Snapshot, 1, 1, 0, 0, {{100, 5}, {99, 1}}, {{101, 2}}};
    b.apply(snap);
    EXPECT_EQ(b.bid_levels(), 2u);
    Msg d{Msg::Type::Delta, 2, 2, 0, 1, {{99, 0}, {98, 4}}, {{101, 3}}};
    b.apply(d);
    EXPECT_EQ(b.bid_levels(), 2u);  // 99 removed, 98 added
    auto before = b.checksum();
    b.apply(snap);
    EXPECT_NE(b.checksum(), before);
    Book c;
    c.apply(snap);
    EXPECT_EQ(b.checksum(), c.checksum()) << "a snapshot fully resets the book";
}

namespace {
Msg snap(int64_t u) { return {Msg::Type::Snapshot, u, u, 0, 0, {{100, 5}, {99, 1}}, {{101, 2}}}; }
Msg delta(int64_t u, int64_t price, int64_t size) { return {Msg::Type::Delta, u, u, 0, 0, {{price, size}}, {}}; }
}  // namespace

TEST(Gaps, ContiguousDeltasStayValid) {
    Book b;
    EXPECT_EQ(b.apply(delta(5, 98, 1)), Status::Gap) << "no snapshot yet";
    b.apply(snap(10));
    EXPECT_EQ(b.apply(delta(11, 98, 1)), Status::Ok);
    EXPECT_EQ(b.apply(delta(12, 97, 1)), Status::Ok);
    EXPECT_EQ(b.state(), State::Valid);
}

TEST(Gaps, MissingMessageMakesBookUnreliableUntilSnapshot) {
    Book b;
    b.apply(snap(10));
    EXPECT_EQ(b.apply(delta(12, 98, 1)), Status::Gap);
    EXPECT_EQ(b.state(), State::Unreliable);
    EXPECT_EQ(b.apply(delta(13, 97, 1)), Status::Gap) << "deltas ignored while unreliable";
    EXPECT_EQ(b.bid_levels(), 2u);
    b.apply(snap(20));
    EXPECT_EQ(b.state(), State::Valid);
    EXPECT_EQ(b.apply(delta(21, 96, 1)), Status::Ok);
}

TEST(Gaps, SwapIsDetectedAndDuplicateIgnored) {
    Book b;
    b.apply(snap(10));
    EXPECT_EQ(b.apply(delta(11, 98, 1)), Status::Ok);
    EXPECT_EQ(b.apply(delta(11, 98, 7)), Status::OutOfOrder) << "duplicate";
    EXPECT_EQ(b.state(), State::Valid);
    EXPECT_EQ(b.apply(delta(13, 97, 1)), Status::Gap) << "12 and 13 swapped: 13 arrives first";
    EXPECT_EQ(b.apply(delta(12, 96, 1)), Status::OutOfOrder);
    EXPECT_EQ(b.state(), State::Unreliable);
}

TEST(Checkpoint, RestoreVerifiesChecksumAndResumes) {
    Book b;
    b.apply(snap(10));
    b.apply(delta(11, 98, 1));
    Snapshot good = b.snapshot();
    b.apply(delta(13, 97, 1));
    EXPECT_THROW(b.snapshot(), std::logic_error) << "never checkpoint an unreliable book";
    Snapshot bad = good;
    bad.bids[0].size += 1;
    EXPECT_THROW(b.restore(bad), std::invalid_argument);
    EXPECT_EQ(b.state(), State::Unreliable);
    b.restore(good);
    EXPECT_EQ(b.state(), State::Valid);
    EXPECT_EQ(b.checksum(), good.checksum);
    EXPECT_EQ(b.apply(delta(12, 97, 1)), Status::Ok) << "resumes right after the checkpoint";
}

// ---- M4: the flat-array book must equal the map book --------------------------------------------

namespace {
constexpr int64_t T = ArraySide<true>::kTick;
Msg msnap(int64_t u, std::vector<Level> b, std::vector<Level> a) { return {Msg::Type::Snapshot, u, u, 0, 0, std::move(b), std::move(a)}; }
Msg mdelta(int64_t u, std::vector<Level> b, std::vector<Level> a) { return {Msg::Type::Delta, u, u, 0, 0, std::move(b), std::move(a)}; }
}  // namespace

TEST(ArrayBook, MatchesMapBookOnRandomizedStreams) {
    for (unsigned seed = 1; seed <= 50; ++seed) {
        std::srand(seed);
        Book m; ArrayBook a;
        int64_t mid = 1'140'000 * T;
        std::vector<Level> b0, a0;
        for (int i = 1; i <= 50; ++i) { b0.push_back({mid - i * T, i}); a0.push_back({mid + i * T, i}); }
        auto s = msnap(1, b0, a0);
        m.apply(s); a.apply(s);
        for (int64_t u = 2; u < 2000; ++u) {
            std::vector<Level> bb, aa;
            for (int k = 0; k < 4; ++k) {
                int64_t off = (std::rand() % 120) * T;
                int64_t q = std::rand() % 3 == 0 ? 0 : (std::rand() % 1000 + 1);
                (std::rand() % 2 ? bb : aa).push_back({std::rand() % 2 ? mid - off : mid + off, q});
            }
            auto d = mdelta(u, bb, aa);
            ASSERT_EQ(m.apply(d), a.apply(d));
            ASSERT_EQ(m.best_bid().price, a.best_bid().price) << "seed " << seed << " u " << u;
            ASSERT_EQ(m.best_ask().price, a.best_ask().price);
        }
        EXPECT_EQ(m.checksum(), a.checksum()) << "seed " << seed;
        EXPECT_EQ(m.bid_levels(), a.bid_levels());
    }
}

TEST(ArrayBook, RejectsOffTickAndOutOfWindowPrices) {
    ArrayBook a;
    a.apply(msnap(1, {{100'000 * T, 1}}, {}));
    EXPECT_THROW(a.apply(mdelta(2, {{100'000 * T + 1, 1}}, {})), std::invalid_argument);
    EXPECT_THROW(a.apply(mdelta(2, {{(100'000 + ArraySide<true>::kSlots) * T, 1}}, {})), std::out_of_range);
}

TEST(ArrayBook, CheckpointRoundTripMatchesMap) {
    Book m; ArrayBook a;
    auto s = msnap(1, {{100 * T, 5}, {99 * T, 1}}, {{101 * T, 2}});
    m.apply(s); a.apply(s);
    auto cm = m.snapshot(), ca = a.snapshot();
    EXPECT_EQ(cm.checksum, ca.checksum);
    ArrayBook r;
    r.restore(cm);
    EXPECT_EQ(r.checksum(), m.checksum());
}

TEST(ArrayBook, ClearRebasesForDistantSnapshotAndMatchesMap) {
    Book m; ArrayBook a;
    auto s1 = msnap(1, {{100'000 * T, 5}}, {{100'010 * T, 2}});
    EXPECT_EQ(m.apply(s1), Status::Ok);
    EXPECT_EQ(a.apply(s1), Status::Ok);
    EXPECT_EQ(m.checksum(), a.checksum());

    // Shift > $30,000 away (350,000 ticks > 262,144 kSlots window) via a post-clear snapshot.
    auto s2 = msnap(10, {{450'000 * T, 8}, {449'999 * T, 3}}, {{450'005 * T, 4}});
    EXPECT_EQ(m.apply(s2), Status::Ok);
    EXPECT_EQ(a.apply(s2), Status::Ok);
    EXPECT_EQ(m.best_bid().price, a.best_bid().price);
    EXPECT_EQ(m.best_ask().price, a.best_ask().price);
    EXPECT_EQ(m.checksum(), a.checksum());

    auto d = mdelta(11, {{449'999 * T, 0}, {450'001 * T, 9}}, {{450'005 * T, 7}});
    EXPECT_EQ(m.apply(d), a.apply(d));
    EXPECT_EQ(m.best_bid().price, a.best_bid().price);
    EXPECT_EQ(m.checksum(), a.checksum());
}

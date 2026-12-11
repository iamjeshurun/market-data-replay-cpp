#include <gtest/gtest.h>

#include "book.hpp"

using namespace replay;

TEST(ParseFixed, ExactDecimalScaling) {
    EXPECT_EQ(parse_fixed("114013.70"), 11401370000000LL);
    EXPECT_EQ(parse_fixed("0.001"), 100000LL);
    EXPECT_EQ(parse_fixed("6"), 600000000LL);
    EXPECT_THROW(parse_fixed("1.123456789"), std::invalid_argument);
    EXPECT_THROW(parse_fixed("1e5"), std::invalid_argument);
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

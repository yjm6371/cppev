#include <ev_timestamp.h>

#include <gtest/gtest.h>

#include <cmath>
#include <string>
#include <thread>
#include <chrono>

namespace {

TEST(EvTimestampTest, DefaultConstructedIsInvalid) {
    cppev::EvTimestamp ts;
    EXPECT_FALSE(ts.isValid());
}

TEST(EvTimestampTest, InvalidFactoryIsInvalid) {
    cppev::EvTimestamp ts = cppev::EvTimestamp::invalid();
    EXPECT_FALSE(ts.isValid());
}

TEST(EvTimestampTest, NowIsValid) {
    cppev::EvTimestamp ts = cppev::EvTimestamp::now();
    EXPECT_TRUE(ts.isValid());
}

TEST(EvTimestampTest, NowSecondsSinceEpochIsPositive) {
    cppev::EvTimestamp ts = cppev::EvTimestamp::now();
    EXPECT_GT(ts.secondsSinceEpoch(), 0.0);
}

TEST(EvTimestampTest, FromNowSecondsPositive) {
    cppev::EvTimestamp base = cppev::EvTimestamp::now();
    cppev::EvTimestamp future = cppev::EvTimestamp::fromNowSeconds(1.0);
    EXPECT_GT(future, base);
}

TEST(EvTimestampTest, FromNowSecondsNegative) {
    cppev::EvTimestamp base = cppev::EvTimestamp::now();
    cppev::EvTimestamp past = cppev::EvTimestamp::fromNowSeconds(-1.0);
    EXPECT_LT(past, base);
}

TEST(EvTimestampTest, SubtractionGivesApproximateDelta) {
    cppev::EvTimestamp ts = cppev::EvTimestamp::now();
    cppev::EvTimestamp shifted = ts + 5.0;
    double diff = shifted - ts;
    EXPECT_NEAR(diff, 5.0, 1e-9);
}

TEST(EvTimestampTest, AdditionShiftsTimestamp) {
    cppev::EvTimestamp ts = cppev::EvTimestamp::now();
    cppev::EvTimestamp shifted = ts + 3.0;
    EXPECT_GT(shifted, ts);
}

TEST(EvTimestampTest, ComparisonLess) {
    cppev::EvTimestamp earlier = cppev::EvTimestamp::now();
    cppev::EvTimestamp later = earlier + 1.0;
    EXPECT_LT(earlier, later);
}

TEST(EvTimestampTest, ComparisonLessEqual) {
    cppev::EvTimestamp ts = cppev::EvTimestamp::now();
    EXPECT_LE(ts, ts);
}

TEST(EvTimestampTest, ComparisonGreater) {
    cppev::EvTimestamp earlier = cppev::EvTimestamp::now();
    cppev::EvTimestamp later = earlier + 1.0;
    EXPECT_GT(later, earlier);
}

TEST(EvTimestampTest, ComparisonEqual) {
    cppev::EvTimestamp ts = cppev::EvTimestamp::now();
    cppev::EvTimestamp same = ts + 0.0;
    EXPECT_EQ(ts, same);
}

TEST(EvTimestampTest, ComparisonNotEqual) {
    cppev::EvTimestamp a = cppev::EvTimestamp::now();
    cppev::EvTimestamp b = a + 1.0;
    EXPECT_NE(a, b);
}

TEST(EvTimestampTest, ToStringNotEmpty) {
    cppev::EvTimestamp ts = cppev::EvTimestamp::now();
    std::string s = ts.toString();
    EXPECT_FALSE(s.empty());
}

TEST(EvTimestampTest, OrderingConsistency) {
    cppev::EvTimestamp a = cppev::EvTimestamp::now();
    cppev::EvTimestamp b = a + 1.0;
    EXPECT_TRUE(a < b);
    EXPECT_FALSE(b < a);
    EXPECT_NE(a, b);
}

}  // namespace

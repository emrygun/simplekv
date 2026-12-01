#include "util/bloom.h"

#include <string>

#include <gtest/gtest.h>

#include "test_util.h"

namespace simplekv {
namespace {

TEST(BloomTest, NoFalseNegatives) {
    BloomFilterBuilder builder(10);
    for (int i = 0; i < 10000; ++i) {
        builder.AddKey(test::NumKey(i));
    }
    const std::string filter = builder.Finish();
    for (int i = 0; i < 10000; ++i) {
        EXPECT_TRUE(BloomFilterMayMatch(filter, test::NumKey(i))) << i;
    }
}

TEST(BloomTest, FalsePositiveRateIsLow) {
    BloomFilterBuilder builder(10);
    for (int i = 0; i < 10000; ++i) {
        builder.AddKey(test::NumKey(i));
    }
    const std::string filter = builder.Finish();
    int hits = 0;
    for (int i = 10000; i < 20000; ++i) {
        hits += BloomFilterMayMatch(filter, test::NumKey(i)) ? 1 : 0;
    }
    // ~0.9% (~90 hits) expected at 10 bits/key (see bloom.h); allow slack.
    EXPECT_LT(hits, 300);
}

TEST(BloomTest, SizeIsAboutBitsPerKey) {
    BloomFilterBuilder builder(10);
    for (int i = 0; i < 1000; ++i) {
        builder.AddKey(test::NumKey(i));
    }
    EXPECT_EQ(builder.Finish().size(), 1000u * 10 / 8 + 1);  // bits + k byte
}

TEST(BloomTest, EmptyFilterMatchesNothingAddedButIsSafe) {
    const std::string filter = BloomFilterBuilder(10).Finish();
    EXPECT_FALSE(BloomFilterMayMatch(filter, "anything"));
    // Malformed / missing filters must not cause false negatives.
    EXPECT_TRUE(BloomFilterMayMatch("", "anything"));
}

}  // namespace
}  // namespace simplekv

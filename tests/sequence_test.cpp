#include "db/sequence.h"

#include <set>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

namespace simplekv {
namespace {

TEST(SequenceGeneratorTest, StartsAtOneAndCountsUp) {
    SequenceGenerator gen;

    EXPECT_EQ(gen.LastSequence(), 0u);
    EXPECT_EQ(gen.Allocate(), 1u);
    EXPECT_EQ(gen.Allocate(), 2u);
    EXPECT_EQ(gen.LastSequence(), 2u);
}

TEST(SequenceGeneratorTest, AllocateRangeReturnsFirstOfRange) {
    SequenceGenerator gen;

    EXPECT_EQ(gen.Allocate(5), 1u);  // reserves 1..5
    EXPECT_EQ(gen.LastSequence(), 5u);
    EXPECT_EQ(gen.Allocate(), 6u);
}

TEST(SequenceGeneratorTest, StartsFromGivenLastSequence) {
    SequenceGenerator gen(100);

    EXPECT_EQ(gen.LastSequence(), 100u);
    EXPECT_EQ(gen.Allocate(), 101u);
}

TEST(SequenceGeneratorTest, SetLastSequenceResetsCounter) {
    SequenceGenerator gen;
    gen.Allocate(3);

    gen.SetLastSequence(42);
    EXPECT_EQ(gen.LastSequence(), 42u);
    EXPECT_EQ(gen.Allocate(), 43u);
}

TEST(SequenceGeneratorTest, ConcurrentAllocationsAreUnique) {
    SequenceGenerator gen;
    constexpr int kThreads = 4;
    constexpr int kPerThread = 10000;

    std::vector<std::vector<SequenceNumber>> seen(kThreads);
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&gen, &seen, t] {
            for (int i = 0; i < kPerThread; ++i) {
                seen[static_cast<std::size_t>(t)].push_back(gen.Allocate());
            }
        });
    }
    for (auto& th : threads) {
        th.join();
    }

    std::set<SequenceNumber> all;
    for (const auto& v : seen) {
        all.insert(v.begin(), v.end());
    }
    EXPECT_EQ(all.size(), static_cast<std::size_t>(kThreads * kPerThread));
    EXPECT_EQ(*all.begin(), 1u);
    EXPECT_EQ(*all.rbegin(), static_cast<SequenceNumber>(kThreads * kPerThread));
    EXPECT_EQ(gen.LastSequence(), static_cast<SequenceNumber>(kThreads * kPerThread));
}

}  // namespace
}  // namespace simplekv

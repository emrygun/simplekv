#include "db/compaction.h"

#include <gtest/gtest.h>

namespace simplekv {
namespace {

CompactionOptions Options() {
    CompactionOptions o;
    o.level0_file_num_compaction_trigger = 2;
    o.max_levels = 3;
    o.size_ratio_percent = 200;
    return o;
}

TEST(PickCompactionTest, NothingToDo) {
    EXPECT_FALSE(PickCompaction(Options(), {0, 0, 0, 0}));
    EXPECT_FALSE(PickCompaction(Options(), {1, 0, 0, 0}));  // L0 below trigger
}

TEST(PickCompactionTest, L0ReachesTrigger) {
    const auto task = PickCompaction(Options(), {2, 0, 0, 0});
    ASSERT_TRUE(task);
    EXPECT_EQ(task->upper_level, 0);
    EXPECT_EQ(task->lower_level, 1);
}

TEST(PickCompactionTest, L0WaitsWhileL1IsLargeEnough) {
    // 4 / 2 = 200% is not < 200%: L1 is already big relative to L0.
    EXPECT_FALSE(PickCompaction(Options(), {2, 4, 8, 16}));
    // One more L0 file: 4 / 3 = 133% < 200%.
    const auto task = PickCompaction(Options(), {3, 4, 8, 16});
    ASSERT_TRUE(task);
    EXPECT_EQ(task->upper_level, 0);
}

TEST(PickCompactionTest, LowerLevelTooSmall) {
    // L1 -> L2: 1 / 1 = 100% < 200%.
    const auto task = PickCompaction(Options(), {0, 1, 1, 0});
    ASSERT_TRUE(task);
    EXPECT_EQ(task->upper_level, 1);
    EXPECT_EQ(task->lower_level, 2);
}

TEST(PickCompactionTest, LastLevelIsNeverAnUpperLevel) {
    EXPECT_FALSE(PickCompaction(Options(), {0, 0, 0, 5}));
}

}  // namespace
}  // namespace simplekv

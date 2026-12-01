#include "simplekv/options.h"

#include <filesystem>
#include <functional>
#include <stdexcept>

#include <gtest/gtest.h>

#include "simplekv/db.h"
#include "test_util.h"

namespace simplekv {
namespace {

// Default options with one field changed by `edit`.
DBOptions With(const std::function<void(DBOptions&)>& edit) {
    DBOptions o;
    edit(o);
    return o;
}

TEST(OptionsTest, DefaultsAreValid) {
    EXPECT_NO_THROW(DBOptions{}.Validate());
}

TEST(OptionsTest, MaxLevelsMustBeInRange) {
    EXPECT_THROW(With([](auto& o) { o.compaction.max_levels = 0; }).Validate(),
                 std::invalid_argument);
    EXPECT_THROW(With([](auto& o) { o.compaction.max_levels = kNumLevels; }).Validate(),
                 std::invalid_argument);
    EXPECT_NO_THROW(With([](auto& o) { o.compaction.max_levels = 1; }).Validate());
    EXPECT_NO_THROW(With([](auto& o) { o.compaction.max_levels = kNumLevels - 1; }).Validate());
}

TEST(OptionsTest, RejectsNonPositiveValues) {
    EXPECT_THROW(With([](auto& o) { o.compaction.size_ratio_percent = 0; }).Validate(),
                 std::invalid_argument);
    EXPECT_THROW(With([](auto& o) { o.compaction.size_ratio_percent = -100; }).Validate(),
                 std::invalid_argument);
    EXPECT_THROW(With([](auto& o) { o.compaction.target_file_size = 0; }).Validate(),
                 std::invalid_argument);
    EXPECT_THROW(With([](auto& o) { o.memtable.max_size = 0; }).Validate(),
                 std::invalid_argument);
    EXPECT_THROW(With([](auto& o) { o.table.block_size = 0; }).Validate(),
                 std::invalid_argument);
    EXPECT_THROW(With([](auto& o) { o.table.bloom_bits_per_key = 0; }).Validate(),
                 std::invalid_argument);
}

TEST(OptionsTest, OpenRejectsBadOptionsBeforeTouchingDisk) {
    test::TempDir dir;
    const std::string path = dir.file("db");
    EXPECT_THROW(DB::Open(With([](auto& o) { o.compaction.max_levels = 0; }), path),
                 std::invalid_argument);
    EXPECT_FALSE(std::filesystem::exists(path));
}

}  // namespace
}  // namespace simplekv

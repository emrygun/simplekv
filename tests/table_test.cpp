#include "table/table.h"
#include "table/table_builder.h"

#include <stdexcept>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "simplekv/error.h"
#include "test_util.h"

namespace simplekv {
namespace {

using test::IKey;
using test::NumKey;

class TableTest : public ::testing::Test {
protected:
    // Small blocks so a few hundred entries span many data blocks.
    TableOptions SmallBlocks() {
        TableOptions o;
        o.block_size = 256;
        return o;
    }

    std::shared_ptr<TableReader> Build(const std::vector<std::pair<std::string, std::string>>& kvs,
                                       std::shared_ptr<BlockCache> cache = nullptr,
                                       std::uint64_t file_number = 1) {
        const std::string path = dir_.file("t.sst");
        TableBuilder builder(SmallBlocks(), path);
        for (const auto& [k, v] : kvs) {
            builder.Add(k, v);
        }
        builder.Finish();
        return TableReader::Open(path, file_number, std::move(cache));
    }

    std::vector<std::pair<std::string, std::string>> Entries(int n) {
        std::vector<std::pair<std::string, std::string>> kvs;
        for (int i = 0; i < n; ++i) {
            kvs.emplace_back(IKey(NumKey(i), static_cast<SequenceNumber>(i + 1)),
                             "value" + std::to_string(i));
        }
        return kvs;
    }

    test::TempDir dir_;
};

TEST_F(TableTest, IteratesEverythingAcrossBlocks) {
    const auto kvs = Entries(500);
    auto table = Build(kvs);
    auto it = table->NewIterator();
    it->SeekToFirst();
    EXPECT_EQ(test::Drain(it.get()), kvs);
}

TEST_F(TableTest, SeekLandsOnFirstKeyAtOrAfterTarget) {
    const auto kvs = Entries(500);
    auto table = Build(kvs);
    auto it = table->NewIterator();

    for (int i = 0; i < 500; i += 37) {
        it->Seek(kvs[static_cast<std::size_t>(i)].first);
        ASSERT_TRUE(it->Valid());
        EXPECT_EQ(it->key(), kvs[static_cast<std::size_t>(i)].first);
    }
    it->Seek(IKey("a", 1));
    ASSERT_TRUE(it->Valid());
    EXPECT_EQ(it->key(), kvs.front().first);
    it->Seek(IKey("z", 1));
    EXPECT_FALSE(it->Valid());
}

TEST_F(TableTest, GetFindsValuesTombstonesAndSnapshots) {
    auto table = Build({
        {IKey("a", 3), "a3"},
        {IKey("b", 8, ValueType::kDeletion), ""},
        {IKey("b", 4), "b4"},
        {IKey("c", 2), "c2"},
    });
    std::string v;
    ASSERT_EQ(table->Get(LookupKey("a"), &v), GetResult::kFound);
    EXPECT_EQ(v, "a3");
    EXPECT_EQ(table->Get(LookupKey("b"), &v), GetResult::kDeleted);
    ASSERT_EQ(table->Get(LookupKey("b", 7), &v), GetResult::kFound);
    EXPECT_EQ(v, "b4");
    EXPECT_EQ(table->Get(LookupKey("c", 1), &v), GetResult::kNotFound);
    EXPECT_EQ(table->Get(LookupKey("bb"), &v), GetResult::kNotFound);
    EXPECT_EQ(table->Get(LookupKey("zzz"), &v), GetResult::kNotFound);
}

TEST_F(TableTest, MetadataKeyRangeAndMaxSeq) {
    auto table = Build({
        {IKey("apple", 7), "x"},
        {IKey("mango", 42), "y"},
        {IKey("zebra", 3), "z"},
    }, nullptr, 17);
    EXPECT_EQ(table->smallest_user_key(), "apple");
    EXPECT_EQ(table->largest_user_key(), "zebra");
    EXPECT_EQ(table->max_sequence(), 42u);
    EXPECT_EQ(table->file_number(), 17u);
}

TEST_F(TableTest, InKeyRange) {
    auto table = Build({{IKey("c", 1), "x"}, {IKey("m", 2), "y"}});  // covers [c, m]

    // One key: both ends inclusive.
    EXPECT_TRUE(table->InKeyRange("c"));
    EXPECT_TRUE(table->InKeyRange("f"));  // not in the file, but in range
    EXPECT_TRUE(table->InKeyRange("m"));
    EXPECT_FALSE(table->InKeyRange("b"));
    EXPECT_FALSE(table->InKeyRange("n"));

    // EndsBefore: largest < key.
    EXPECT_TRUE(table->EndsBefore("n"));
    EXPECT_FALSE(table->EndsBefore("m"));
    EXPECT_FALSE(table->EndsBefore("a"));

    // StartsAtOrAfter: smallest >= key.
    EXPECT_TRUE(table->StartsAtOrAfter("c"));
    EXPECT_TRUE(table->StartsAtOrAfter("a"));
    EXPECT_FALSE(table->StartsAtOrAfter("d"));
}

TEST_F(TableTest, BloomFilterRejectsAbsentKeys) {
    const auto kvs = Entries(1000);
    auto table = Build(kvs);
    for (int i = 0; i < 1000; ++i) {
        EXPECT_TRUE(table->KeyMayMatch(NumKey(i)));
    }
    int false_positives = 0;
    for (int i = 1000; i < 2000; ++i) {
        false_positives += table->KeyMayMatch(NumKey(i)) ? 1 : 0;
    }
    EXPECT_LT(false_positives, 50);
}

TEST_F(TableTest, BlockCacheServesRepeatedReads) {
    auto cache = std::make_shared<BlockCache>(1 << 20);
    auto table = Build(Entries(500), cache);
    const std::size_t after_open = cache->usage();

    std::string v;
    ASSERT_EQ(table->Get(LookupKey(NumKey(250)), &v), GetResult::kFound);
    const std::size_t after_first = cache->usage();
    EXPECT_GT(after_first, after_open);

    ASSERT_EQ(table->Get(LookupKey(NumKey(250)), &v), GetResult::kFound);
    EXPECT_EQ(cache->usage(), after_first);  // hit: nothing new cached
}

TEST(BlockCacheTest, EvictsLeastRecentlyUsed) {
    const auto block = [](std::size_t n) {
        BlockBuilder b;
        b.Add(IKey("k", 1), std::string(n, 'x'));
        return std::make_shared<const Block>(std::string(b.Finish()));
    };
    auto b1 = block(100);
    BlockCache cache(3 * b1->size());
    cache.Insert(1, 0, b1);
    cache.Insert(1, 1, block(100));
    cache.Insert(1, 2, block(100));
    ASSERT_NE(cache.Lookup(1, 0), nullptr);  // touch 0: now 1 is the LRU
    cache.Insert(1, 3, block(100));
    EXPECT_EQ(cache.Lookup(1, 1), nullptr);
    EXPECT_NE(cache.Lookup(1, 0), nullptr);
    EXPECT_NE(cache.Lookup(1, 3), nullptr);
    EXPECT_LE(cache.usage(), 3 * b1->size());
}

TEST_F(TableTest, RejectsNonTableFile) {
    const std::string path = dir_.file("junk.sst");
    {
        WritableFile f(path);
        f.Append(std::string(100, 'j'));
        f.Close();
    }
    EXPECT_THROW(TableReader::Open(path, 1, nullptr), CorruptionError);
}

TEST_F(TableTest, FinishOnEmptyTableThrows) {
    TableBuilder builder(SmallBlocks(), dir_.file("empty.sst"));
    EXPECT_THROW(builder.Finish(), std::logic_error);
}

}  // namespace
}  // namespace simplekv

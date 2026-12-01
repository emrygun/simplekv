#include "table/merging_iterator.h"

#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "db/db_iter.h"
#include "db/memtable.h"
#include "test_util.h"

namespace simplekv {
namespace {

using memtable::MemTable;
using test::IKey;

using KVs = std::vector<std::pair<std::string, std::string>>;

std::unique_ptr<Iterator> Merge(const std::vector<MemTable*>& mems) {
    std::vector<std::unique_ptr<Iterator>> children;
    for (MemTable* m : mems) {
        children.push_back(m->NewIterator());
    }
    return NewMergingIterator(std::move(children));
}

TEST(MemTableIteratorTest, YieldsInternalKeysInOrder) {
    MemTable mt;
    mt.Add(1, ValueType::kValue, "b", "b1");
    mt.Add(2, ValueType::kValue, "a", "a2");
    mt.Add(3, ValueType::kDeletion, "b", "");
    auto it = mt.NewIterator();
    it->SeekToFirst();
    EXPECT_EQ(test::Drain(it.get()), (KVs{
        {IKey("a", 2), "a2"},
        {IKey("b", 3, ValueType::kDeletion), ""},
        {IKey("b", 1), "b1"},
    }));
}

TEST(MemTableIteratorTest, SeekAndEmpty) {
    MemTable mt;
    auto empty = mt.NewIterator();
    empty->SeekToFirst();
    EXPECT_FALSE(empty->Valid());

    mt.Add(1, ValueType::kValue, "a", "1");
    mt.Add(2, ValueType::kValue, "c", "2");
    auto it = mt.NewIterator();
    it->Seek(IKey("b", kMaxSequenceNumber));
    ASSERT_TRUE(it->Valid());
    EXPECT_EQ(it->key(), IKey("c", 2));
    it->Seek(IKey("d", kMaxSequenceNumber));
    EXPECT_FALSE(it->Valid());
}

TEST(MemTableIteratorTest, OutlivesTheMemTable) {
    std::unique_ptr<Iterator> it;
    {
        auto mt = std::make_unique<MemTable>();
        mt->Add(1, ValueType::kValue, "k", "v");
        it = mt->NewIterator();
    }
    it->SeekToFirst();
    ASSERT_TRUE(it->Valid());
    EXPECT_EQ(it->value(), "v");
}

TEST(MergingIteratorTest, MergesSortedStreams) {
    MemTable newer, older;
    older.Add(1, ValueType::kValue, "a", "a1");
    older.Add(2, ValueType::kValue, "c", "c2");
    newer.Add(3, ValueType::kValue, "b", "b3");
    newer.Add(4, ValueType::kValue, "a", "a4");

    auto it = Merge({&newer, &older});
    it->SeekToFirst();
    EXPECT_EQ(test::Drain(it.get()), (KVs{
        {IKey("a", 4), "a4"},
        {IKey("a", 1), "a1"},
        {IKey("b", 3), "b3"},
        {IKey("c", 2), "c2"},
    }));

    it->Seek(IKey("b", kMaxSequenceNumber));
    ASSERT_TRUE(it->Valid());
    EXPECT_EQ(it->key(), IKey("b", 3));
}

TEST(MergingIteratorTest, HandlesEmptyChildren) {
    MemTable empty, full;
    full.Add(1, ValueType::kValue, "x", "1");
    auto it = Merge({&empty, &full, &empty});
    it->SeekToFirst();
    EXPECT_EQ(test::Drain(it.get()), (KVs{{IKey("x", 1), "1"}}));

    auto none = NewMergingIterator({});
    none->SeekToFirst();
    EXPECT_FALSE(none->Valid());
}

// ---------------------------------------------------------------- DBIter

class DBIterTest : public ::testing::Test {
protected:
    void SetUp() override {
        older_.Add(1, ValueType::kValue, "a", "a1");
        older_.Add(2, ValueType::kValue, "b", "b2");
        older_.Add(3, ValueType::kValue, "c", "c3");
        newer_.Add(4, ValueType::kValue, "a", "a4");
        newer_.Add(5, ValueType::kDeletion, "b", "");
        newer_.Add(6, ValueType::kValue, "d", "d6");
    }

    KVs Scan(ReadOptions options = {}, std::optional<std::string> seek = std::nullopt) {
        auto it = NewDBIterator(Merge({&newer_, &older_}), std::move(options));
        if (seek) {
            it->Seek(*seek);
        } else {
            it->SeekToFirst();
        }
        return test::Drain(it.get());
    }

    MemTable newer_, older_;
};

TEST_F(DBIterTest, NewestVersionAndTombstonesHidden) {
    EXPECT_EQ(Scan(), (KVs{{"a", "a4"}, {"c", "c3"}, {"d", "d6"}}));
}

TEST_F(DBIterTest, SnapshotSeesOldState) {
    EXPECT_EQ(Scan({.snapshot = 3}), (KVs{{"a", "a1"}, {"b", "b2"}, {"c", "c3"}}));
    EXPECT_EQ(Scan({.snapshot = 4}), (KVs{{"a", "a4"}, {"b", "b2"}, {"c", "c3"}}));
    EXPECT_EQ(Scan({.snapshot = 0}), KVs{});
}

TEST_F(DBIterTest, UpperBoundIsExclusive) {
    EXPECT_EQ(Scan({.upper_bound = "c"}), (KVs{{"a", "a4"}}));
    EXPECT_EQ(Scan({.upper_bound = "a"}), KVs{});
}

TEST_F(DBIterTest, LowerBoundIsInclusive) {
    EXPECT_EQ(Scan({.lower_bound = "c"}), (KVs{{"c", "c3"}, {"d", "d6"}}));
    // "b" is deleted, so the first visible key is "c".
    EXPECT_EQ(Scan({.lower_bound = "b"}), (KVs{{"c", "c3"}, {"d", "d6"}}));
    EXPECT_EQ(Scan({.lower_bound = "e"}), KVs{});
    // Seek below the bound is clamped; Seek above it is honored.
    EXPECT_EQ(Scan({.lower_bound = "c"}, "a"), (KVs{{"c", "c3"}, {"d", "d6"}}));
    EXPECT_EQ(Scan({.lower_bound = "c"}, "d"), (KVs{{"d", "d6"}}));
    EXPECT_EQ(Scan({.lower_bound = "b", .upper_bound = "d"}), (KVs{{"c", "c3"}}));
}

TEST_F(DBIterTest, SeekToUserKey) {
    EXPECT_EQ(Scan({}, "b"), (KVs{{"c", "c3"}, {"d", "d6"}}));
    EXPECT_EQ(Scan({}, "bb"), (KVs{{"c", "c3"}, {"d", "d6"}}));
    EXPECT_EQ(Scan({.snapshot = 3, .upper_bound = "c"}, "b"), (KVs{{"b", "b2"}}));
}

TEST_F(DBIterTest, AllDeletedYieldsNothing) {
    MemTable mt;
    mt.Add(1, ValueType::kValue, "a", "1");
    mt.Add(2, ValueType::kDeletion, "a", "");
    auto it = NewDBIterator(Merge({&mt}), {});
    it->SeekToFirst();
    EXPECT_FALSE(it->Valid());
}

}  // namespace
}  // namespace simplekv

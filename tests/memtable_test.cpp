#include "db/memtable.h"

#include <string>

#include <gtest/gtest.h>

namespace simplekv {
namespace memtable {
namespace {

class MemTableTest : public ::testing::Test {
protected:
    GetResult Lookup(std::string_view key, SequenceNumber seq = kMaxSequenceNumber) {
        value_.clear();
        return mt_.Get(LookupKey(key, seq), &value_);
    }

    MemTable mt_;
    std::string value_;
};

TEST_F(MemTableTest, EmptyTableFindsNothing) {
    EXPECT_EQ(Lookup("a"), GetResult::kNotFound);
    EXPECT_EQ(mt_.LogicalBytes(), 0u);
}

TEST_F(MemTableTest, PutThenGet) {
    mt_.Add(1, ValueType::kValue, "a", "v1");
    ASSERT_EQ(Lookup("a"), GetResult::kFound);
    EXPECT_EQ(value_, "v1");
}

TEST_F(MemTableTest, NewerSequenceWins) {
    mt_.Add(1, ValueType::kValue, "a", "v1");
    mt_.Add(2, ValueType::kValue, "a", "v2");
    ASSERT_EQ(Lookup("a"), GetResult::kFound);
    EXPECT_EQ(value_, "v2");
}

TEST_F(MemTableTest, NewerSequenceWinsRegardlessOfInsertOrder) {
    mt_.Add(2, ValueType::kValue, "a", "v2");
    mt_.Add(1, ValueType::kValue, "a", "v1");
    ASSERT_EQ(Lookup("a"), GetResult::kFound);
    EXPECT_EQ(value_, "v2");
}

TEST_F(MemTableTest, SnapshotReadSeesOlderVersion) {
    mt_.Add(1, ValueType::kValue, "a", "v1");
    mt_.Add(5, ValueType::kValue, "a", "v5");

    ASSERT_EQ(Lookup("a", 1), GetResult::kFound);
    EXPECT_EQ(value_, "v1");
    ASSERT_EQ(Lookup("a", 4), GetResult::kFound);  // newest with seq <= 4
    EXPECT_EQ(value_, "v1");
    ASSERT_EQ(Lookup("a", 5), GetResult::kFound);
    EXPECT_EQ(value_, "v5");
}

TEST_F(MemTableTest, SnapshotBeforeFirstWriteFindsNothing) {
    mt_.Add(5, ValueType::kValue, "a", "v5");
    EXPECT_EQ(Lookup("a", 4), GetResult::kNotFound);
}

TEST_F(MemTableTest, TombstoneReportsDeleted) {
    mt_.Add(1, ValueType::kValue, "a", "v1");
    mt_.Add(2, ValueType::kDeletion, "a", "");
    EXPECT_EQ(Lookup("a"), GetResult::kDeleted);
}

TEST_F(MemTableTest, SnapshotBeforeTombstoneSeesValue) {
    mt_.Add(1, ValueType::kValue, "a", "v1");
    mt_.Add(2, ValueType::kDeletion, "a", "");
    ASSERT_EQ(Lookup("a", 1), GetResult::kFound);
    EXPECT_EQ(value_, "v1");
}

TEST_F(MemTableTest, PutAfterTombstoneResurrectsKey) {
    mt_.Add(1, ValueType::kValue, "a", "v1");
    mt_.Add(2, ValueType::kDeletion, "a", "");
    mt_.Add(3, ValueType::kValue, "a", "v3");
    ASSERT_EQ(Lookup("a"), GetResult::kFound);
    EXPECT_EQ(value_, "v3");
}

TEST_F(MemTableTest, EmptyValueIsAValidValueNotATombstone) {
    mt_.Add(1, ValueType::kValue, "a", "");
    ASSERT_EQ(Lookup("a"), GetResult::kFound);
    EXPECT_EQ(value_, "");
}

TEST_F(MemTableTest, PrefixKeysDoNotMatch) {
    mt_.Add(1, ValueType::kValue, "ab", "x");
    EXPECT_EQ(Lookup("a"), GetResult::kNotFound);  // lower_bound lands on "ab"
    mt_.Add(2, ValueType::kValue, "a", "y");
    ASSERT_EQ(Lookup("ab"), GetResult::kFound);
    EXPECT_EQ(value_, "x");
    ASSERT_EQ(Lookup("a"), GetResult::kFound);
    EXPECT_EQ(value_, "y");
}

TEST_F(MemTableTest, KeysAreIndependent) {
    mt_.Add(1, ValueType::kValue, "a", "1");
    mt_.Add(2, ValueType::kValue, "b", "2");
    mt_.Add(3, ValueType::kDeletion, "a", "");
    EXPECT_EQ(Lookup("a"), GetResult::kDeleted);
    ASSERT_EQ(Lookup("b"), GetResult::kFound);
    EXPECT_EQ(value_, "2");
}

TEST_F(MemTableTest, LogicalBytesCountsKeySeqTypeAndValue) {
    // key + 8 bytes seq + 1 byte type + value, every write counted.
    mt_.Add(1, ValueType::kValue, "abc", "hello");
    EXPECT_EQ(mt_.LogicalBytes(), 3u + 8u + 1u + 5u);
    mt_.Add(2, ValueType::kDeletion, "abc", "");
    EXPECT_EQ(mt_.LogicalBytes(), (3u + 8u + 1u + 5u) + (3u + 8u + 1u));
}

TEST_F(MemTableTest, MarkImmutableSetsFrozen) {
    EXPECT_FALSE(mt_.IsFrozen());
    mt_.MarkImmutable();
    EXPECT_TRUE(mt_.IsFrozen());
}

TEST_F(MemTableTest, ReadsStillWorkAfterMarkImmutable) {
    mt_.Add(1, ValueType::kValue, "a", "v1");
    mt_.MarkImmutable();
    ASSERT_EQ(Lookup("a"), GetResult::kFound);
    EXPECT_EQ(value_, "v1");
}

TEST(MemTableDeathTest, AddAfterMarkImmutableAsserts) {
    MemTable mt;
    mt.MarkImmutable();
    // assert() is compiled out in release builds, so only check in debug.
    EXPECT_DEBUG_DEATH(mt.Add(1, ValueType::kValue, "a", "v"), "immutable memtable");
}

}  // namespace
}  // namespace memtable
}  // namespace simplekv

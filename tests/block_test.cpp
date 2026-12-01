#include "table/block.h"
#include "table/format.h"

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "simplekv/error.h"
#include "test_util.h"

namespace simplekv {
namespace {

using test::IKey;
using test::NumKey;

std::shared_ptr<const Block> BuildBlock(const std::vector<std::pair<std::string, std::string>>& kvs) {
    BlockBuilder builder;
    for (const auto& [k, v] : kvs) {
        builder.Add(k, v);
    }
    return std::make_shared<const Block>(std::string(builder.Finish()));
}

std::vector<std::pair<std::string, std::string>> Entries(int n) {
    std::vector<std::pair<std::string, std::string>> kvs;
    for (int i = 0; i < n; ++i) {
        kvs.emplace_back(IKey(NumKey(i), 1), "value" + std::to_string(i));
    }
    return kvs;
}

TEST(BlockTest, IteratesAllEntriesInOrder) {
    const auto kvs = Entries(100);
    auto it = NewBlockIterator(BuildBlock(kvs));
    it->SeekToFirst();
    EXPECT_EQ(test::Drain(it.get()), kvs);
}

TEST(BlockTest, SingleEntry) {
    const auto kvs = Entries(1);
    auto it = NewBlockIterator(BuildBlock(kvs));
    it->SeekToFirst();
    EXPECT_EQ(test::Drain(it.get()), kvs);
}

TEST(BlockTest, SeekExactAndBetweenKeys) {
    const auto kvs = Entries(50);
    auto it = NewBlockIterator(BuildBlock(kvs));

    for (int i = 0; i < 50; ++i) {
        it->Seek(kvs[static_cast<std::size_t>(i)].first);
        ASSERT_TRUE(it->Valid()) << i;
        EXPECT_EQ(it->key(), kvs[static_cast<std::size_t>(i)].first);
        EXPECT_EQ(it->value(), kvs[static_cast<std::size_t>(i)].second);
    }

    // "key000010" with a newer seq sorts before (key000010, 1): lands on it.
    it->Seek(IKey(NumKey(10), 99));
    ASSERT_TRUE(it->Valid());
    EXPECT_EQ(it->key(), IKey(NumKey(10), 1));

    // Older seq sorts after: lands on the next key.
    it->Seek(IKey(NumKey(10), 0));
    ASSERT_TRUE(it->Valid());
    EXPECT_EQ(it->key(), IKey(NumKey(11), 1));
}

TEST(BlockTest, SeekBeforeFirstAndPastLast) {
    const auto kvs = Entries(20);
    auto it = NewBlockIterator(BuildBlock(kvs));

    it->Seek(IKey("a", 1));
    ASSERT_TRUE(it->Valid());
    EXPECT_EQ(it->key(), kvs.front().first);

    it->Seek(IKey("z", 1));
    EXPECT_FALSE(it->Valid());
}

TEST(BlockTest, VersionsOfSameKeyNewestFirst) {
    const std::vector<std::pair<std::string, std::string>> kvs = {
        {IKey("k", 9), "v9"},
        {IKey("k", 5, ValueType::kDeletion), ""},
        {IKey("k", 1), "v1"},
    };
    auto it = NewBlockIterator(BuildBlock(kvs));
    it->Seek(IKey("k", 6));  // snapshot 6
    ASSERT_TRUE(it->Valid());
    EXPECT_EQ(it->key(), kvs[1].first);
}

TEST(BlockTest, EmptyBlock) {
    BlockBuilder builder;
    auto it = NewBlockIterator(std::make_shared<const Block>(std::string(builder.Finish())));
    it->SeekToFirst();
    EXPECT_FALSE(it->Valid());
    it->Seek(IKey("a", 1));
    EXPECT_FALSE(it->Valid());
}

TEST(BlockTest, ResetAllowsReuse) {
    BlockBuilder builder;
    builder.Add(IKey("x", 1), "1");
    builder.Finish();
    builder.Reset();
    EXPECT_TRUE(builder.empty());
    builder.Add(IKey("a", 1), "2");  // smaller than "x": fine after Reset
    auto it = NewBlockIterator(std::make_shared<const Block>(std::string(builder.Finish())));
    it->SeekToFirst();
    ASSERT_TRUE(it->Valid());
    EXPECT_EQ(it->key(), IKey("a", 1));
}

TEST(BlockTest, CorruptBlockThrows) {
    EXPECT_THROW(Block(std::string("ab")), CorruptionError);
    std::string bad;
    PutFixed32(&bad, 1000);  // claims 1000 entries
    EXPECT_THROW(Block{bad}, CorruptionError);
}

TEST(BlockHandleTest, RoundTrip) {
    const BlockHandle h{123456789012ULL, 4096};
    std::string buf;
    h.EncodeTo(&buf);
    std::string_view in = buf;
    BlockHandle out;
    ASSERT_TRUE(out.DecodeFrom(&in));
    EXPECT_EQ(out.offset, h.offset);
    EXPECT_EQ(out.size, h.size);
    EXPECT_TRUE(in.empty());
}

}  // namespace
}  // namespace simplekv

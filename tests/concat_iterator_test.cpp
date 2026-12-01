#include "table/concat_iterator.h"

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "table/table_builder.h"
#include "test_util.h"

namespace simplekv {
namespace {

using test::IKey;
using test::NumKey;
using KVs = std::vector<std::pair<std::string, std::string>>;

class ConcatIteratorTest : public ::testing::Test {
protected:
    // Three files: keys [0, 10), [10, 20), [20, 30), every key at seq 5.
    void SetUp() override {
        for (int f = 0; f < 3; ++f) {
            KVs kvs;
            for (int i = f * 10; i < (f + 1) * 10; ++i) {
                kvs.emplace_back(IKey(NumKey(i), 5), "v" + std::to_string(i));
            }
            tables_.push_back(Build(kvs, static_cast<std::uint64_t>(f + 1)));
            all_.insert(all_.end(), kvs.begin(), kvs.end());
        }
    }

    std::shared_ptr<TableReader> Build(const KVs& kvs, std::uint64_t file_number) {
        const std::string path = dir_.file(std::to_string(file_number) + ".sst");
        TableOptions o;
        o.block_size = 64;
        TableBuilder builder(o, path);
        for (const auto& [k, v] : kvs) {
            builder.Add(k, v);
        }
        builder.Finish();
        return TableReader::Open(path, file_number, nullptr);
    }

    test::TempDir dir_;
    std::vector<std::shared_ptr<TableReader>> tables_;
    KVs all_;
};

TEST_F(ConcatIteratorTest, SeekToFirstReadsEveryFileInOrder) {
    auto it = NewConcatIterator(tables_);
    it->SeekToFirst();
    EXPECT_EQ(test::Drain(it.get()), all_);
}

TEST_F(ConcatIteratorTest, SeekIntoAMiddleFile) {
    auto it = NewConcatIterator(tables_);
    it->Seek(IKey(NumKey(15), 5));
    const KVs expected(all_.begin() + 15, all_.end());
    EXPECT_EQ(test::Drain(it.get()), expected);
}

TEST_F(ConcatIteratorTest, SeekPastAFileMovesToTheNext) {
    // (key000009, seq 1) sorts after (key000009, seq 5): the first file has
    // nothing >= target, so the iterator continues in the second file.
    auto it = NewConcatIterator(tables_);
    it->Seek(IKey(NumKey(9), 1));
    ASSERT_TRUE(it->Valid());
    EXPECT_EQ(it->key(), IKey(NumKey(10), 5));
}

TEST_F(ConcatIteratorTest, SeekBeforeFirstAndPastLast) {
    auto it = NewConcatIterator(tables_);
    it->Seek(IKey("a", 5));
    ASSERT_TRUE(it->Valid());
    EXPECT_EQ(it->key(), all_.front().first);

    it->Seek(IKey("z", 5));
    EXPECT_FALSE(it->Valid());
}

TEST_F(ConcatIteratorTest, NoTables) {
    auto it = NewConcatIterator({});
    it->SeekToFirst();
    EXPECT_FALSE(it->Valid());
    it->Seek(IKey("a", 1));
    EXPECT_FALSE(it->Valid());
}

}  // namespace
}  // namespace simplekv

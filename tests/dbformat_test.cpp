#include "db/dbformat.h"

#include <algorithm>
#include <string>
#include <vector>

#include <gtest/gtest.h>

namespace simplekv {
namespace {

std::string IKey(std::string_view user_key, SequenceNumber seq, ValueType type) {
    std::string out;
    AppendInternalKey(&out, user_key, seq, type);
    return out;
}

TEST(DbFormatTest, InternalKeyLayout) {
    const std::string k = IKey("abc", 0x123456, ValueType::kValue);
    ASSERT_EQ(k.size(), 3u + 8u);
    EXPECT_EQ(k.substr(0, 3), "abc");
    // footer = seq << 8 | type, native byte order
    EXPECT_EQ(DecodeFixed64(k.data() + 3), (0x123456ULL << 8) | 1u);
}

TEST(DbFormatTest, ViewGettersReadEncodedKey) {
    const std::string k = IKey("user", 42, ValueType::kDeletion);
    const InternalKeyView v(k);
    EXPECT_EQ(v.user_key(), "user");
    EXPECT_EQ(v.sequence(), 42u);
    EXPECT_EQ(v.type(), ValueType::kDeletion);
    // A view, not a copy.
    EXPECT_EQ(v.user_key().data(), k.data());
}

TEST(DbFormatTest, MaxSequenceNumberRoundTrips) {
    const std::string k = IKey("k", kMaxSequenceNumber, ValueType::kValue);
    const InternalKeyView v(k);
    EXPECT_EQ(v.sequence(), kMaxSequenceNumber);
    EXPECT_EQ(v.type(), ValueType::kValue);
}

TEST(DbFormatTest, EmptyUserKey) {
    const std::string k = IKey("", 7, ValueType::kValue);
    const InternalKeyView v(k);
    EXPECT_EQ(v.user_key(), "");
    EXPECT_EQ(v.sequence(), 7u);
}

TEST(DbFormatTest, ComparatorOrdersUserKeyAscThenSeqDesc) {
    std::vector<std::string> keys = {
        IKey("b", 1, ValueType::kValue),
        IKey("a", 1, ValueType::kValue),
        IKey("a", 9, ValueType::kDeletion),
        IKey("ab", 5, ValueType::kValue),
        IKey("a", 5, ValueType::kValue),
    };
    std::sort(keys.begin(), keys.end(), InternalKeyComparator{});

    const std::vector<std::string> expected = {
        IKey("a", 9, ValueType::kDeletion),
        IKey("a", 5, ValueType::kValue),
        IKey("a", 1, ValueType::kValue),
        IKey("ab", 5, ValueType::kValue),
        IKey("b", 1, ValueType::kValue),
    };
    EXPECT_EQ(keys, expected);
}

TEST(DbFormatTest, ComparatorUsesBytesNotFooterForPrefixKeys) {
    // "a" must sort before "a\x00", even though the footer bytes of "a" could
    // compare either way against the extra key byte.
    const InternalKeyComparator cmp;
    EXPECT_TRUE(cmp(IKey("a", 1, ValueType::kValue),
                    IKey(std::string("a\0", 2), 100, ValueType::kValue)));
}

TEST(DbFormatTest, ComparatorEqualKeys) {
    const InternalKeyComparator cmp;
    const std::string a = IKey("x", 3, ValueType::kValue);
    EXPECT_EQ(cmp.Compare(a, a), 0);
    EXPECT_FALSE(cmp(a, a));
}

TEST(DbFormatTest, LookupKeySortsBeforeEntriesWithSameSeq) {
    const LookupKey lk("k", 5);
    const InternalKeyComparator cmp;
    EXPECT_LE(cmp.Compare(lk.internal_key(), IKey("k", 5, ValueType::kValue)), 0);
    EXPECT_LT(cmp.Compare(lk.internal_key(), IKey("k", 5, ValueType::kDeletion)), 0);
    EXPECT_LT(cmp.Compare(lk.internal_key(), IKey("k", 4, ValueType::kValue)), 0);
    EXPECT_GT(cmp.Compare(lk.internal_key(), IKey("k", 6, ValueType::kValue)), 0);
}

TEST(DbFormatTest, LookupKeyViewsShareOneBuffer) {
    const LookupKey lk("hello", 77);
    EXPECT_EQ(lk.user_key(), "hello");
    EXPECT_EQ(lk.sequence(), 77u);
    EXPECT_EQ(lk.internal_key(), IKey("hello", 77, kValueTypeForSeek));

    // memtable_key = varint32(internal key size) | internal key
    std::string_view mk = lk.memtable_key();
    std::string_view ikey;
    ASSERT_TRUE(GetLengthPrefixed(&mk, &ikey));
    EXPECT_TRUE(mk.empty());
    EXPECT_EQ(ikey, lk.internal_key());
    EXPECT_EQ(ikey.data(), lk.internal_key().data());
}

}  // namespace
}  // namespace simplekv

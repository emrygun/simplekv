#include "util/coding.h"

#include <cstdint>
#include <string>

#include <gtest/gtest.h>

namespace simplekv {
namespace {

TEST(CodingTest, Fixed64RoundTrip) {
    std::string buf;
    PutFixed64(&buf, 0x0102030405060708ULL);
    ASSERT_EQ(buf.size(), 8u);
    EXPECT_EQ(DecodeFixed64(buf.data()), 0x0102030405060708ULL);
}

TEST(CodingTest, Fixed64DecodesAtUnalignedOffset) {
    std::string buf = "x";
    PutFixed64(&buf, 0xdeadbeefcafef00dULL);
    EXPECT_EQ(DecodeFixed64(buf.data() + 1), 0xdeadbeefcafef00dULL);
}

TEST(CodingTest, Varint32RoundTripAndSize) {
    struct Case { std::uint32_t value; std::size_t bytes; };
    for (const Case c : {Case{0, 1}, Case{127, 1}, Case{128, 2}, Case{16383, 2},
                         Case{16384, 3}, Case{0xffffffffu, 5}}) {
        std::string buf;
        PutVarint32(&buf, c.value);
        EXPECT_EQ(buf.size(), c.bytes) << c.value;

        std::string_view in = buf;
        std::uint32_t out = 0;
        ASSERT_TRUE(GetVarint32(&in, &out));
        EXPECT_EQ(out, c.value);
        EXPECT_TRUE(in.empty());
    }
}

TEST(CodingTest, Varint32RejectsTruncatedInput) {
    std::string buf;
    PutVarint32(&buf, 300);  // two bytes
    std::string_view in(buf.data(), 1);
    std::uint32_t out = 0;
    EXPECT_FALSE(GetVarint32(&in, &out));
}

TEST(CodingTest, LengthPrefixedReadsSequentially) {
    std::string buf;
    PutLengthPrefixed(&buf, "hello");
    PutLengthPrefixed(&buf, "");
    PutLengthPrefixed(&buf, "world");

    std::string_view in = buf;
    std::string_view a, b, c;
    ASSERT_TRUE(GetLengthPrefixed(&in, &a));
    ASSERT_TRUE(GetLengthPrefixed(&in, &b));
    ASSERT_TRUE(GetLengthPrefixed(&in, &c));
    EXPECT_EQ(a, "hello");
    EXPECT_EQ(b, "");
    EXPECT_EQ(c, "world");
    EXPECT_TRUE(in.empty());
}

TEST(CodingTest, LengthPrefixedRejectsShortPayload) {
    std::string buf;
    PutLengthPrefixed(&buf, "hello");
    std::string_view in(buf.data(), buf.size() - 1);
    std::string_view out;
    EXPECT_FALSE(GetLengthPrefixed(&in, &out));
}

}  // namespace
}  // namespace simplekv

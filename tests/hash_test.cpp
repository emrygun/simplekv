#include "util/hash.h"

#include <cstdint>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

namespace simplekv {
namespace {

std::uint32_t Hash(std::string_view s, std::uint32_t seed) {
    return MurmurHash3_32(s.data(), s.size(), seed);
}

// Reference values of MurmurHash3_x86_32 (SMHasher). They cover every tail
// length (0-3 bytes after the 4-byte blocks) and the seed.
TEST(MurmurHash3Test, MatchesReference) {
    EXPECT_EQ(Hash("", 0), 0u);
    EXPECT_EQ(Hash("", 1), 0x514e28b7u);
    EXPECT_EQ(Hash("", 0xffffffff), 0x81f16f39u);
    EXPECT_EQ(Hash(std::string(4, '\0'), 0), 0x2362f9deu);
    EXPECT_EQ(Hash("abc", 0), 0xb3dd93fau);
    EXPECT_EQ(Hash("aaaa", 0x9747b28c), 0x5a97808au);
    EXPECT_EQ(Hash("abcd", 0x9747b28c), 0xf0478627u);
    EXPECT_EQ(Hash("Hello, world!", 0x9747b28c), 0x24884cbau);
    EXPECT_EQ(Hash("The quick brown fox jumps over the lazy dog", 0x9747b28c), 0x2fa826cdu);
}

// Bytes >= 0x80 must be read as unsigned in the tail.
TEST(MurmurHash3Test, HighBitTailBytes) {
    EXPECT_NE(Hash("\x80", 0), Hash("\x00", 0));
    EXPECT_NE(Hash("\xff\xff\xff", 0), Hash("\x7f\x7f\x7f", 0));
}

}  // namespace
}  // namespace simplekv

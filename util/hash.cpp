#include "util/hash.h"

#include <bit>

#include "util/coding.h"

namespace simplekv {

namespace {

// Final avalanche: every input bit affects every output bit.
std::uint32_t FMix32(std::uint32_t h) {
    h ^= h >> 16;
    h *= 0x85ebca6b;
    h ^= h >> 13;
    h *= 0xc2b2ae35;
    h ^= h >> 16;
    return h;
}

}  // namespace

std::uint32_t MurmurHash3_32(const char* data, std::size_t n, std::uint32_t seed) {
    constexpr std::uint32_t c1 = 0xcc9e2d51;
    constexpr std::uint32_t c2 = 0x1b873593;

    std::uint32_t h = seed;

    // Body: 4-byte blocks.
    const std::size_t num_blocks = n / 4;
    for (std::size_t i = 0; i < num_blocks; ++i) {
        std::uint32_t k = DecodeFixed32(data + i * 4);
        k *= c1;
        k = std::rotl(k, 15);
        k *= c2;

        h ^= k;
        h = std::rotl(h, 13);
        h = h * 5 + 0xe6546b64;
    }

    // Tail: the last 0-3 bytes, read as unsigned.
    const auto* tail = reinterpret_cast<const std::uint8_t*>(data + num_blocks * 4);
    std::uint32_t k = 0;
    switch (n & 3) {
        case 3:
            k ^= std::uint32_t{tail[2]} << 16;
            [[fallthrough]];
        case 2:
            k ^= std::uint32_t{tail[1]} << 8;
            [[fallthrough]];
        case 1:
            k ^= tail[0];
            k *= c1;
            k = std::rotl(k, 15);
            k *= c2;
            h ^= k;
            break;
        default:
            break;
    }

    // Length is mixed in so that inputs differing only in trailing zero
    // bytes hash differently.
    h ^= static_cast<std::uint32_t>(n);
    return FMix32(h);
}

}  // namespace simplekv

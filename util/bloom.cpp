#include "util/bloom.h"

#include <algorithm>
#include <cassert>

#include "util/hash.h"

namespace simplekv {

namespace {

// Any fixed seed works; kept from LevelDB's BloomHash.
std::uint32_t BloomHash(std::string_view key) {
    return MurmurHash3_32(key.data(), key.size(), 0xbc9f1d34);
}

}  // namespace

BloomFilterBuilder::BloomFilterBuilder(int bits_per_key)
    : bits_per_key_(bits_per_key),
      // k = ln(2) * bits_per_key minimizes the false positive rate.
      num_probes_(std::clamp(static_cast<int>(bits_per_key_ * 0.69), 1, 30)) {
    assert(bits_per_key >= 1 && "checked by TableOptions::Validate");
}

void BloomFilterBuilder::AddKey(std::string_view key) {
    hashes_.push_back(BloomHash(key));
}

std::string BloomFilterBuilder::Finish() const {
    // At least 64 bits, so tiny filters do not have a huge false positive rate.
    std::size_t bits = std::max<std::size_t>(
        hashes_.size() * static_cast<std::size_t>(bits_per_key_), 64);
    const std::size_t bytes = (bits + 7) / 8;
    bits = bytes * 8;

    std::string filter(bytes, '\0');
    for (std::uint32_t h : hashes_) {
        // Double hashing: probe j is at h + j * delta (mod bits).
        const std::uint32_t delta = (h >> 17) | (h << 15);  // rotate right 17
        for (int j = 0; j < num_probes_; ++j) {
            const std::size_t bit = h % bits;
            filter[bit / 8] = static_cast<char>(filter[bit / 8] | (1 << (bit % 8)));
            h += delta;
        }
    }
    filter.push_back(static_cast<char>(num_probes_));
    return filter;
}

bool BloomFilterMayMatch(std::string_view filter, std::string_view key) {
    if (filter.size() < 2) {
        return true;
    }
    const std::size_t bits = (filter.size() - 1) * 8;
    const int k = static_cast<std::uint8_t>(filter.back());
    if (k < 1 || k > 30) {
        return true;  // unknown encoding: be safe
    }
    std::uint32_t h = BloomHash(key);
    const std::uint32_t delta = (h >> 17) | (h << 15);
    for (int j = 0; j < k; ++j) {
        const std::size_t bit = h % bits;
        if ((filter[bit / 8] & (1 << (bit % 8))) == 0) {
            return false;
        }
        h += delta;
    }
    return true;
}

}  // namespace simplekv

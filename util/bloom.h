#ifndef SIMPLEKV_UTIL_BLOOM_H
#define SIMPLEKV_UTIL_BLOOM_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace simplekv {

// Bloom filter over the user keys of one SST:
// 
//   bits_per_key | k  | bytes/key | theory  | measured
//   -------------+----+-----------+---------+-------------------------
//         5      |  3 |   0.625   | 9.2 %   | 9.0  / 9.4  / 14.3 %
//         8      |  5 |   1.0     | 2.2 %   | 2.2  / 2.3  / 3.1 %
//        10      |  6 |   1.25    | 0.84 %  | 0.87 / 0.89 / 1.46 %  <- default
//        12      |  8 |   1.5     | 0.31 %  | 0.33 / 0.35 / 0.46 %
//        16      | 11 |   2.0     | 0.05 %  | 0.05 / 0.05 / 0.07 %
//
//
// Filter format: bit array (m/8 bytes) | uint8 k. Storing k lets a reader
// decode a filter built with a different bits_per_key.
class BloomFilterBuilder {
public:
    // bits_per_key >= 1 (TableOptions::Validate checks it).
    explicit BloomFilterBuilder(int bits_per_key = 10);

    void AddKey(std::string_view key);
    // Builds the filter from the keys added so far.
    std::string Finish() const;

private:
    int bits_per_key_;
    int num_probes_;
    std::vector<std::uint32_t> hashes_;
};

// False means the key is definitely absent. 
// An empty or malformed filter matches everything (never a false negative).
bool BloomFilterMayMatch(std::string_view filter, std::string_view key);

}  // namespace simplekv

#endif  // SIMPLEKV_UTIL_BLOOM_H

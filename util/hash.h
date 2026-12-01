#ifndef SIMPLEKV_UTIL_HASH_H
#define SIMPLEKV_UTIL_HASH_H

#include <cstddef>
#include <cstdint>

namespace simplekv {

std::uint32_t MurmurHash3_32(const char* data, std::size_t n, std::uint32_t seed);

}  // namespace simplekv

#endif  // SIMPLEKV_UTIL_HASH_H

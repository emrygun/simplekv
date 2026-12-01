#ifndef SIMPLEKV_TYPES_H
#define SIMPLEKV_TYPES_H

#include <cstdint>

namespace simplekv {

// Every write gets the next sequence number; reads see the versions with
// seq <= their snapshot.
using SequenceNumber = std::uint64_t;

// seq and type are packed into one fixed64 (seq << 8 | type), leaving 56 bits
// for the sequence number.
inline constexpr SequenceNumber kMaxSequenceNumber = (SequenceNumber{1} << 56) - 1;

}  // namespace simplekv

#endif  // SIMPLEKV_TYPES_H

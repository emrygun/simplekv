#ifndef SIMPLEKV_TABLE_FORMAT_H
#define SIMPLEKV_TABLE_FORMAT_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "db/dbformat.h"

namespace simplekv {

// SST file layout
//
//   data block 0 | data block 1 | ... | filter | index block | footer
//
//   data block  : internal key -> value (see block.h)
//   filter      : bloom filter over every user key in the file (see bloom.h)
//   index block : last internal key of each data block -> its BlockHandle
//   footer      : Footer below, fixed size, always at the end of the file
//
// TODO(checksum)
struct BlockHandle {
    std::uint64_t offset = 0;
    std::uint64_t size = 0;

    std::uint64_t end() const { return offset + size; }

    void EncodeTo(std::string* dst) const;     // varint64 offset | varint64 size
    bool DecodeFrom(std::string_view* input);  // advances input
};

// The last bytes of an SST. A reader starts here to find everything else.
//
// filter.offset | filter.size | index.offset | index.size | max_seq | magic (fixed64 each, 48 bytes)
struct Footer {
    static constexpr std::size_t kEncodedLength = 6 * sizeof(std::uint64_t);

    BlockHandle filter;
    BlockHandle index;
    SequenceNumber max_seq = 0;

    void EncodeTo(std::string* dst) const;

    // False if input is not kEncodedLength bytes or the magic is wrong.
    bool DecodeFrom(std::string_view input);
};

}  // namespace simplekv

#endif  // SIMPLEKV_TABLE_FORMAT_H

#ifndef SIMPLEKV_TABLE_BLOCK_H
#define SIMPLEKV_TABLE_BLOCK_H

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "simplekv/iterator.h"

namespace simplekv {

// Block format:
//
//   entry* | offset[0] ... offset[n-1] | n
//   entry  = varint32 key_size | varint32 value_size | key | value
//   offset = fixed32 offset of an entry, n = fixed32 number of entries
//
// Every key is stored in full and every entry has an offset, so Seek is a
// plain binary search over the entries.
//
// Keys are encoded internal keys and must be added in InternalKeyComparator order.
class BlockBuilder {
public:
    void Add(std::string_view key, std::string_view value);

    // Appends the offset array; the result stays valid until Reset().
    std::string_view Finish();
    void Reset();

    std::size_t CurrentSizeEstimate() const;
    bool empty() const { return buffer_.empty(); }

private:
    std::string buffer_;
    std::vector<std::uint32_t> offsets_;
    bool finished_ = false;
};

// An immutable, parsed block. Owns its bytes; iterators point into them.
class Block {
public:
    // Throws CorruptionError if the offset array is malformed.
    explicit Block(std::string contents);

    std::size_t size() const { return data_.size(); }

private:
    friend class BlockIterator;

    std::string data_;
    std::uint32_t offsets_start_ = 0;  // where the offset array starts
    std::uint32_t num_entries_ = 0;
};

// The iterator holds the shared_ptr, so the block outlives it.
std::unique_ptr<Iterator> NewBlockIterator(std::shared_ptr<const Block> block);

}  // namespace simplekv

#endif  // SIMPLEKV_TABLE_BLOCK_H

#ifndef SIMPLEKV_TABLE_TABLE_H
#define SIMPLEKV_TABLE_TABLE_H

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include "db/dbformat.h"
#include "util/file.h"
#include "simplekv/iterator.h"
#include "table/block.h"
#include "table/block_cache.h"
#include "table/format.h"

namespace simplekv {

// Reads one SST. 
// 
// Open loads the footer, filter and index into memory; 
// data blocks are read on demand through the block cache.
//
// Immutable after Open, so it is safe to share between threads. 
// Iterators keep the reader alive.
class TableReader : public std::enable_shared_from_this<TableReader> {
public:
    // cache may be null. Throws CorruptionError on a corrupt file.
    static std::shared_ptr<TableReader> Open(const std::string& path,
                                             std::uint64_t file_number,
                                             std::shared_ptr<BlockCache> cache);

    // Newest version of the key visible at its sequence number. Keys outside
    // [smallest_user_key, largest_user_key] return kNotFound without a read.
    GetResult Get(const LookupKey& key, std::string* value) const;

    // Iterates encoded internal keys.
    std::unique_ptr<Iterator> NewIterator() const;

    // Bloom filter check; false means the user key is not in this file.
    bool KeyMayMatch(std::string_view user_key) const;

    // True if smallest_user_key <= user_key <= largest_user_key.
    bool InKeyRange(std::string_view user_key) const;

    // True if every key in the file is < user_key (largest_user_key < user_key).
    bool EndsBefore(std::string_view user_key) const;

    // True if every key in the file is >= user_key (smallest_user_key >= user_key).
    bool StartsAtOrAfter(std::string_view user_key) const;

    // A data block, from the cache or the file.
    std::shared_ptr<const Block> ReadBlock(const BlockHandle& handle) const;

    std::uint64_t file_number() const {
        return file_number_;
    }
    std::uint64_t file_size() const { 
        return file_.size(); 
    }
    const std::string& smallest_user_key() const { 
        return smallest_user_key_; 
    }
    const std::string& largest_user_key() const { 
        return largest_user_key_; 
    }
    SequenceNumber max_sequence() const { 
        return max_seq_; 
    }

private:
    TableReader(const std::string& path, std::uint64_t file_number,
                std::shared_ptr<BlockCache> cache);

    void ReadKeyRange();

    RandomAccessFile file_;
    const std::uint64_t file_number_;
    const std::shared_ptr<BlockCache> cache_;
    std::shared_ptr<const Block> index_block_;
    std::string filter_;
    std::string smallest_user_key_;
    std::string largest_user_key_;
    SequenceNumber max_seq_ = 0;
};

}  // namespace simplekv

#endif  // SIMPLEKV_TABLE_TABLE_H

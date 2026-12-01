#ifndef SIMPLEKV_TABLE_BLOCK_CACHE_H
#define SIMPLEKV_TABLE_BLOCK_CACHE_H

#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <unordered_map>

#include "table/block.h"

namespace simplekv {

class BlockCache {
public:
    explicit BlockCache(std::size_t capacity_bytes) : capacity_(capacity_bytes) {}

    // Null on a miss. A hit becomes the most recently used entry.
    std::shared_ptr<const Block> Lookup(std::uint64_t file_number, std::uint64_t offset);

    // Inserts (or replaces) and evicts least recently used blocks over capacity.
    void Insert(std::uint64_t file_number, std::uint64_t offset,
                std::shared_ptr<const Block> block);

    std::size_t usage() const;

private:
    struct Key {
        std::uint64_t file_number;
        std::uint64_t offset;
        bool operator==(const Key&) const = default;
    };
    struct KeyHash {
        std::size_t operator()(const Key& k) const {
            return std::hash<std::uint64_t>{}(k.file_number * 0x9e3779b97f4a7c15ULL ^ k.offset);
        }
    };
    struct Entry {
        Key key;
        std::shared_ptr<const Block> block;
    };

    const std::size_t capacity_;
    mutable std::mutex mutex_;
    std::list<Entry> lru_;  // most recently used at front
    std::unordered_map<Key, std::list<Entry>::iterator, KeyHash> index_;
    std::size_t usage_ = 0;
};

}  // namespace simplekv

#endif  // SIMPLEKV_TABLE_BLOCK_CACHE_H

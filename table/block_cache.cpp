#include "table/block_cache.h"

#include <utility>

namespace simplekv {

std::shared_ptr<const Block> BlockCache::Lookup(std::uint64_t file_number,
                                                std::uint64_t offset) {
    std::lock_guard lock(mutex_);

    const auto it = index_.find(Key{file_number, offset});

    if (it == index_.end()) {
        return nullptr;
    }

    lru_.splice(lru_.begin(), lru_, it->second);  // move to front
    return it->second->block;
}

void BlockCache::Insert(std::uint64_t file_number, std::uint64_t offset,
                        std::shared_ptr<const Block> block) {
    std::lock_guard lock(mutex_);

    const Key key{file_number, offset};

    if (const auto it = index_.find(key); it != index_.end()) {
        usage_ -= it->second->block->size();
        lru_.erase(it->second);
        index_.erase(it);
    }
    usage_ += block->size();
    lru_.push_front(Entry{key, std::move(block)});
    index_.emplace(key, lru_.begin());

    // Always keep the block just inserted, even if it alone is over capacity.
    while (usage_ > capacity_ && lru_.size() > 1) {
        usage_ -= lru_.back().block->size();
        index_.erase(lru_.back().key);
        lru_.pop_back();
    }
}

std::size_t BlockCache::usage() const {
    std::lock_guard lock(mutex_);
    return usage_;
}

}  // namespace simplekv

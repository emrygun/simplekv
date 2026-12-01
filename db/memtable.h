#ifndef SIMPLEKV_DB_MEMTABLE_H
#define SIMPLEKV_DB_MEMTABLE_H

#include <atomic>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include <folly/ConcurrentSkipList.h>

#include "simplekv/options.h"
#include "db/dbformat.h"
#include "simplekv/iterator.h"

namespace simplekv {
namespace memtable {

// One skiplist element is one encoded entry, a single std::string
// (RocksDB: the arena entry built in MemTable::Add):
//   varint32(internal_key size) | user_key | fixed64(seq << 8 | type)
//   | varint32(value size) | value
// The prefix up to the value is the same as LookupKey::memtable_key().

// Returns the internal key of an encoded entry (a view, no copy).
inline std::string_view EntryInternalKey(std::string_view entry) {
    std::string_view internal_key;
    [[maybe_unused]] const bool ok = GetLengthPrefixed(&entry, &internal_key);
    assert(ok && "corrupt memtable entry");
    return internal_key;
}

// Orders encoded entries by their internal key only. The value bytes are
// never read, so a LookupKey::memtable_key() works as a lower_bound probe.
struct MemTableKeyComparator {
    bool operator()(const std::string& a, const std::string& b) const {
        return InternalKeyComparator{}(EntryInternalKey(a), EntryInternalKey(b));
    }
};

class MemTable {
public:
    // id orders memtables by creation and becomes the SST file number when the memtable is flushed.
    explicit MemTable(std::uint64_t id = 0);

    MemTable(const MemTable&) = delete;
    MemTable& operator=(const MemTable&) = delete;
    MemTable(MemTable&&) = delete;
    MemTable& operator=(MemTable&&) = delete;

    void Add(SequenceNumber seq, ValueType type,
             std::string_view key, std::string_view value);

    GetResult Get(const LookupKey& key, std::string* value) const;

    // Iterates encoded internal keys in order. Safe to use while writers keep
    // adding; the iterator pins the skiplist, so it may outlive the MemTable.
    std::unique_ptr<Iterator> NewIterator() const;

    std::uint64_t id() const { return id_; }
    bool IsEmpty() const { return LogicalBytes() == 0; }

    std::size_t LogicalBytes() const {
        return logical_bytes_.load(std::memory_order_relaxed);
    }

    bool IsFrozen() const {
        return frozen_.load(std::memory_order_relaxed);
    }

    // Called when this memtable is moved to the immutable list; Add must not
    // be called afterwards.
    void MarkImmutable() {
        frozen_.store(true, std::memory_order_relaxed);
    }

private:
    const std::uint64_t id_;
    std::atomic_bool frozen_ = false;

    using SkipList = folly::ConcurrentSkipList<std::string, MemTableKeyComparator>;

    static constexpr int kHeadHeight = 10;

    // Accessor needs a shared_ptr to the list, hence createInstance.
    std::shared_ptr<SkipList> list_;
    std::atomic_size_t logical_bytes_{0};
};

}  // namespace memtable
}  // namespace simplekv

#endif  // SIMPLEKV_DB_MEMTABLE_H

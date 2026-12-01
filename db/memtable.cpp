#include "db/memtable.h"

#include <cassert>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <utility>

#include "util/coding.h"

namespace SIMPLEKV_NAMESPACE {
namespace memtable {
namespace {

// Splits an encoded entry into its internal key and value (views).
void DecodeEntry(std::string_view entry, std::string_view* internal_key,
                 std::string_view* value) {
    // [[maybe_unused]]
    bool ok = GetLengthPrefixed(&entry, internal_key);
    ok = ok && GetLengthPrefixed(&entry, value);
    assert(ok && "corrupt memtable entry");
}

// Iterator for the memtable
class MemTableIterator final : public Iterator {
public:
    template <typename SkipList>
    explicit MemTableIterator(const std::shared_ptr<SkipList>& list)
        : accessor_(list), it_(accessor_.end()) {}

    bool Valid() const override { 
        return it_ != accessor_.end(); 
    }

    void SeekToFirst() override {
        it_ = accessor_.begin();
        Load();
    }

    void Seek(std::string_view target) override {
        // The skiplist compares whole entries, so wrap the target in a probe
        // (length prefix + internal key; no value part is needed).
        probe_.clear();
        PutLengthPrefixed(&probe_, target);
        it_ = accessor_.lower_bound(probe_);
        Load();
    }

    void Next() override {
        assert(Valid());
        ++it_;
        Load();
    }

    std::string_view key() const override { return key_; }
    std::string_view value() const override { return value_; }

private:
    void Load() {
        if (Valid()) {
            DecodeEntry(*it_, &key_, &value_);
        }
    }

    using List = folly::ConcurrentSkipList<std::string, MemTableKeyComparator>;
    List::Accessor accessor_;
    List::iterator it_;
    std::string probe_;
    std::string_view key_;
    std::string_view value_;
};

}  // namespace

MemTable::MemTable(std::uint64_t id)
    : id_(id), list_(SkipList::createInstance(kHeadHeight)) {}

void MemTable::Add(SequenceNumber seq, ValueType type,
                   std::string_view key, std::string_view value) {
    assert(!IsFrozen() && "write into an immutable memtable");
    const std::size_t internal_key_size = key.size() + kInternalKeyFooterSize;
    assert(internal_key_size <= std::numeric_limits<std::uint32_t>::max());
    assert(value.size() <= std::numeric_limits<std::uint32_t>::max());

    std::string entry;
    entry.reserve(5 + internal_key_size + 5 + value.size());
    PutVarint32(&entry, static_cast<std::uint32_t>(internal_key_size));
    AppendInternalKey(&entry, key, seq, type);
    PutLengthPrefixed(&entry, value);

    // Logical size, independent of the encoding: key + seq + type + value.
    const std::size_t bytes =
        key.size() + sizeof(SequenceNumber) + sizeof(ValueType) + value.size();

    // An Accessor pins the list: nodes are only reclaimed after the last
    // Accessor goes away. Hold it only for the duration of an operation.
    SkipList::Accessor accessor(list_);
    accessor.add(std::move(entry));
    logical_bytes_.fetch_add(bytes, std::memory_order_relaxed);
}

GetResult MemTable::Get(const LookupKey& key, std::string* value) const {
    SkipList::Accessor accessor(list_);
    auto it = accessor.lower_bound(key.memtable_key());
    if (it == accessor.end()) {
        return GetResult::kNotFound;
    }

    std::string_view internal_key;
    std::string_view stored;
    DecodeEntry(*it, &internal_key, &stored);

    const InternalKeyView ikey(internal_key);
    if (ikey.user_key() != key.user_key()) {
        return GetResult::kNotFound;
    }
    if (ikey.type() == ValueType::kDeletion) {
        return GetResult::kDeleted;
    }
    value->assign(stored);
    return GetResult::kFound;
}

std::unique_ptr<Iterator> MemTable::NewIterator() const {
    return std::make_unique<MemTableIterator>(list_);
}

}  // namespace memtable
}  // namespace simplekv

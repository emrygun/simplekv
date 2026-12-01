#ifndef SIMPLEKV_DB_DBFORMAT_H
#define SIMPLEKV_DB_DBFORMAT_H

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "simplekv/types.h"
#include "util/coding.h"

#define SIMPLEKV_NAMESPACE simplekv

namespace SIMPLEKV_NAMESPACE {

enum class ValueType : std::uint8_t {
    kDeletion = 0,
    kValue = 1,
};

// Point lookup result in one memtable or SST. kDeleted (a tombstone) is
// distinct from kNotFound: it stops the search in older sources.
enum class GetResult {
    kNotFound,
    kFound,
    kDeleted,
};

// Lookups use the largest type, so for equal (user_key, seq) the probe sorts
// before every real entry.
inline constexpr ValueType kValueTypeForSeek = ValueType::kValue;

// Size of the packed (seq, type) footer at the end of an internal key.
inline constexpr std::size_t kInternalKeyFooterSize = 8;

inline std::uint64_t PackSequenceAndType(SequenceNumber seq, ValueType type) {
    assert(seq <= kMaxSequenceNumber);
    return (seq << 8) | static_cast<std::uint64_t>(type);
}

// Internal key encoding (same as RocksDB):
//   user_key | fixed64(seq << 8 | type)
inline void AppendInternalKey(std::string* dst, std::string_view user_key,
                              SequenceNumber seq, ValueType type) {
    dst->append(user_key);
    PutFixed64(dst, PackSequenceAndType(seq, type));
}

// Non-owning view over an encoded internal key. Nothing is parsed up front:
// each getter is pointer arithmetic, plus one 8-byte decode for seq and type.
// RocksDB does the same with free functions (ExtractUserKey, ...).
class InternalKeyView {
public:
    explicit InternalKeyView(std::string_view rep) : rep_(rep) {
        assert(rep_.size() >= kInternalKeyFooterSize);
    }

    std::string_view rep() const { return rep_; }
    std::string_view user_key() const {
        return rep_.substr(0, rep_.size() - kInternalKeyFooterSize);
    }
    std::uint64_t footer() const {
        return DecodeFixed64(rep_.data() + rep_.size() - kInternalKeyFooterSize);
    }
    SequenceNumber sequence() const { return footer() >> 8; }
    ValueType type() const { return static_cast<ValueType>(footer() & 0xff); }

private:
    std::string_view rep_;
};

// The single ordering rule for internal keys, shared by every layer
// (memtable, merge iterators, SSTs): user_key ascending, then the packed
// footer descending. A larger footer means a larger seq, so for a given key
// the newest version comes first and lower_bound(user_key, snapshot_seq)
// lands on the newest visible one.
struct InternalKeyComparator {
    int Compare(std::string_view a, std::string_view b) const {
        const InternalKeyView ka(a);
        const InternalKeyView kb(b);
        if (const int cmp = ka.user_key().compare(kb.user_key()); cmp != 0) {
            return cmp;
        }
        const std::uint64_t fa = ka.footer();
        const std::uint64_t fb = kb.footer();
        return fa > fb ? -1 : (fa < fb ? 1 : 0);
    }

    bool operator()(std::string_view a, std::string_view b) const {
        return Compare(a, b) < 0;
    }
};

// Probe for a read: "the newest version of user_key visible at seq".
// Reading with kMaxSequenceNumber returns the latest version; reading with a
// smaller seq gives a snapshot read.
//
// One buffer, three views into it (RocksDB's LookupKey layout):
//   varint32(internal_key size) | user_key | fixed64(seq << 8 | type)
//   \____________________ memtable_key() ____________________/
//                                \______ internal_key() _______/
//                                \ user_key() /
class LookupKey {
public:
    explicit LookupKey(std::string_view user_key,
                       SequenceNumber seq = kMaxSequenceNumber) {
        rep_.reserve(5 + user_key.size() + kInternalKeyFooterSize);
        PutVarint32(&rep_, static_cast<std::uint32_t>(user_key.size() + kInternalKeyFooterSize));
        key_offset_ = rep_.size();
        AppendInternalKey(&rep_, user_key, seq, kValueTypeForSeek);
    }

    // Same prefix as a memtable entry, so it can be the skiplist probe.
    const std::string& memtable_key() const { return rep_; }
    std::string_view internal_key() const {
        return std::string_view(rep_).substr(key_offset_);
    }
    std::string_view user_key() const { return InternalKeyView(internal_key()).user_key(); }
    SequenceNumber sequence() const { return InternalKeyView(internal_key()).sequence(); }

private:
    std::string rep_;
    std::size_t key_offset_ = 0;
};

}  // namespace simplekv

#endif  // SIMPLEKV_DB_DBFORMAT_H

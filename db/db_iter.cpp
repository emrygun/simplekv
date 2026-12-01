#include "db/db_iter.h"

#include <cassert>
#include <utility>

#include "db/dbformat.h"

namespace simplekv {
namespace {

class DBIter final : public Iterator {
public:
    DBIter(std::unique_ptr<Iterator> internal, ReadOptions options)
        : iter_(std::move(internal)), options_(std::move(options)) {}

    bool Valid() const override { return valid_; }

    void SeekToFirst() override {
        if (options_.lower_bound) {
            SeekInternal(*options_.lower_bound);
            return;
        }
        iter_->SeekToFirst();
        FindNextUserEntry(/*skipping=*/false);
    }

    // A target below lower_bound is clamped to it (as in RocksDB).
    void Seek(std::string_view target) override {
        if (options_.lower_bound && target < *options_.lower_bound) {
            target = *options_.lower_bound;
        }
        SeekInternal(target);
    }

    void Next() override {
        assert(Valid());
        // Older versions of the current key must be skipped. The internal
        // iterator moves on, so the key is saved first (block iterators reuse
        // their key buffer).
        skip_key_.assign(key());
        iter_->Next();
        FindNextUserEntry(/*skipping=*/true);
    }

    std::string_view key() const override {
        return InternalKeyView(iter_->key()).user_key();
    }
    std::string_view value() const override { return iter_->value(); }

private:
    void SeekInternal(std::string_view target) {
        // Newest version of target visible at the snapshot, or the next key.
        iter_->Seek(LookupKey(target, options_.snapshot).internal_key());
        FindNextUserEntry(/*skipping=*/false);
    }

    // Same algorithm as LevelDB's DBIter::FindNextUserEntry.
    void FindNextUserEntry(bool skipping) {
        for (; iter_->Valid(); iter_->Next()) {
            const InternalKeyView ikey(iter_->key());
            // Checked first so that tombstones and hidden versions past the
            // bound are never walked.
            if (options_.upper_bound && ikey.user_key() >= *options_.upper_bound) {
                break;
            }
            if (ikey.sequence() > options_.snapshot) {
                continue;  // written after the snapshot
            }
            if (skipping && ikey.user_key() == skip_key_) {
                continue;  // older version of a key already handled
            }
            if (ikey.type() == ValueType::kDeletion) {
                // Hide this key's older versions too.
                skip_key_.assign(ikey.user_key());
                skipping = true;
                continue;
            }
            valid_ = true;
            return;
        }
        valid_ = false;
    }

    std::unique_ptr<Iterator> iter_;
    const ReadOptions options_;
    std::string skip_key_;
    bool valid_ = false;
};

}  // namespace

std::unique_ptr<Iterator> NewDBIterator(std::unique_ptr<Iterator> internal,
                                        ReadOptions options) {
    return std::make_unique<DBIter>(std::move(internal), std::move(options));
}

}  // namespace simplekv

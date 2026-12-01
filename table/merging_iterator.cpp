#include "table/merging_iterator.h"

#include <cassert>
#include <utility>

#include "db/dbformat.h"

namespace simplekv {
namespace {

// Picks the smallest child with a linear scan
class MergingIterator final : public Iterator {
public:
    explicit MergingIterator(std::vector<std::unique_ptr<Iterator>> children)
        : children_(std::move(children)) {}

    bool Valid() const override { return current_ != nullptr; }

    void SeekToFirst() override {
        for (auto& child : children_) {
            child->SeekToFirst();
        }
        FindSmallest();
    }

    void Seek(std::string_view target) override {
        for (auto& child : children_) {
            child->Seek(target);
        }
        FindSmallest();
    }

    void Next() override {
        assert(Valid());
        current_->Next();
        FindSmallest();
    }

    std::string_view key() const override { return current_->key(); }
    std::string_view value() const override { return current_->value(); }

private:
    void FindSmallest() {
        current_ = nullptr;
        for (auto& child : children_) {
            // Strict < keeps the earlier (newer) child on ties.
            if (child->Valid() &&
                (current_ == nullptr || cmp_(child->key(), current_->key()))) {
                current_ = child.get();
            }
        }
    }

    std::vector<std::unique_ptr<Iterator>> children_;
    Iterator* current_ = nullptr;
    InternalKeyComparator cmp_;
};

}  // namespace

std::unique_ptr<Iterator> NewMergingIterator(std::vector<std::unique_ptr<Iterator>> children) {
    return std::make_unique<MergingIterator>(std::move(children));
}

}  // namespace simplekv

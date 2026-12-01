#include "table/concat_iterator.h"

#include <algorithm>
#include <cassert>
#include <utility>

#include "db/dbformat.h"

namespace simplekv {
namespace {

class ConcatIterator final : public Iterator {
public:
    explicit ConcatIterator(std::vector<std::shared_ptr<TableReader>> tables)
        : tables_(std::move(tables)) {}

    bool Valid() const override { return current_ && current_->Valid(); }

    void SeekToFirst() override {
        OpenTable(0);
        if (current_) current_->SeekToFirst();
        SkipEmptyTables();
    }

    void Seek(std::string_view target) override {
        // Every table before the first one whose largest key >= target holds
        // only smaller keys, so start there.
        const std::string_view user_key = InternalKeyView(target).user_key();
        const auto it = std::partition_point(tables_.begin(), tables_.end(), [&](const auto& t) {
            return t->EndsBefore(user_key);
        });
        OpenTable(static_cast<std::size_t>(it - tables_.begin()));
        if (current_) current_->Seek(target);
        SkipEmptyTables();
    }

    void Next() override {
        assert(Valid());
        current_->Next();
        SkipEmptyTables();
    }

    std::string_view key() const override { return current_->key(); }
    std::string_view value() const override { return current_->value(); }

private:
    // Iterator over tables_[i]; null past the last table.
    void OpenTable(std::size_t i) {
        index_ = i;
        current_ = i < tables_.size() ? tables_[i]->NewIterator() : nullptr;
    }

    // At the end of a table, moves on to the first entry of the next one.
    void SkipEmptyTables() {
        while (current_ && !current_->Valid()) {
            OpenTable(index_ + 1);
            if (current_) current_->SeekToFirst();
        }
    }

    const std::vector<std::shared_ptr<TableReader>> tables_;
    std::size_t index_ = 0;
    std::unique_ptr<Iterator> current_;
};

}  // namespace

std::unique_ptr<Iterator> NewConcatIterator(std::vector<std::shared_ptr<TableReader>> tables) {
    return std::make_unique<ConcatIterator>(std::move(tables));
}

}  // namespace simplekv

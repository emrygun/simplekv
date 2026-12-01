#include "table/table.h"

#include <cassert>
#include <utility>

#include "simplekv/error.h"
#include "util/bloom.h"

namespace simplekv {

namespace {

// Walks the index block, and for each index entry the data block it points
// to (LevelDB: TwoLevelIterator; mini-lsm: SsTableIterator).
class TableIterator final : public Iterator {
public:
    TableIterator(std::shared_ptr<const TableReader> table, std::unique_ptr<Iterator> index)
        : table_(std::move(table)), index_(std::move(index)) {}

    bool Valid() const override { return block_ && block_->Valid(); }

    void SeekToFirst() override {
        index_->SeekToFirst();
        LoadBlock();
        if (block_) block_->SeekToFirst();
        SkipEmptyBlocks();
    }

    void Seek(std::string_view target) override {
        // The first block whose last key >= target holds the first key >= target.
        index_->Seek(target);
        LoadBlock();
        if (block_) block_->Seek(target);
        SkipEmptyBlocks();
    }

    void Next() override {
        assert(Valid());
        block_->Next();
        SkipEmptyBlocks();
    }

    std::string_view key() const override { return block_->key(); }
    std::string_view value() const override { return block_->value(); }

private:
    // Opens the data block the index points at; null past the last block.
    void LoadBlock() {
        block_.reset();
        if (!index_->Valid()) {
            return;
        }
        std::string_view encoded = index_->value();
        BlockHandle handle;
        if (!handle.DecodeFrom(&encoded)) {
            throw CorruptionError("table: bad index entry");
        }
        block_ = NewBlockIterator(table_->ReadBlock(handle));
    }

    // At the end of a block, moves on to the first entry of the next one.
    void SkipEmptyBlocks() {
        while (block_ && !block_->Valid()) {
            index_->Next();
            LoadBlock();
            if (block_) block_->SeekToFirst();
        }
    }

    std::shared_ptr<const TableReader> table_;
    std::unique_ptr<Iterator> index_;  // over the index block
    std::unique_ptr<Iterator> block_;  // over the current data block
};

}  // namespace

TableReader::TableReader(const std::string& path, std::uint64_t file_number, std::shared_ptr<BlockCache> cache)
    : file_(path), file_number_(file_number), cache_(std::move(cache)) {}

// 
std::shared_ptr<TableReader> TableReader::Open(const std::string& path,
                                               std::uint64_t file_number,
                                               std::shared_ptr<BlockCache> cache) {
    std::shared_ptr<TableReader> t(new TableReader(path, file_number, std::move(cache)));


    // 1. Footer: the last Footer::kEncodedLength bytes.
    const std::uint64_t size = t->file_.size();
    if (size < Footer::kEncodedLength) {
        throw CorruptionError("table: too small", path);
    }

    const std::uint64_t footer_offset = size - Footer::kEncodedLength;
    Footer footer;
    if (!footer.DecodeFrom(t->file_.Read(footer_offset, Footer::kEncodedLength))) {
        throw CorruptionError("table: bad footer", path);
    }
    if (footer.filter.end() > footer_offset || footer.index.end() > footer_offset) {
        throw CorruptionError("table: footer points past the end", path);
    }

    // ----
    // 2. Filter and index, kept in memory for the life of the reader.
    t->max_seq_ = footer.max_seq;
    t->filter_ = t->file_.Read(footer.filter.offset, footer.filter.size);
    t->index_block_ =
        std::make_shared<const Block>(t->file_.Read(footer.index.offset, footer.index.size));

    // 3. Smallest and largest user key, to skip files that cannot hold a key.
    t->ReadKeyRange();
    return t;
}

void TableReader::ReadKeyRange() {
    // Largest: the last index key is the last key of the last data block.
    auto index = NewBlockIterator(index_block_);
    for (index->SeekToFirst(); index->Valid(); index->Next()) {
        largest_user_key_.assign(InternalKeyView(index->key()).user_key());
    }
    // Smallest: the first key of the file.
    auto it = NewIterator();
    it->SeekToFirst();
    if (!it->Valid()) {
        throw CorruptionError("table: no entries");
    }
    smallest_user_key_.assign(InternalKeyView(it->key()).user_key());
}

std::shared_ptr<const Block> TableReader::ReadBlock(const BlockHandle& handle) const {
    if (cache_) {
        if (auto block = cache_->Lookup(file_number_, handle.offset)) {
            return block;
        }
    }
    auto block = std::make_shared<const Block>(file_.Read(handle.offset, handle.size));
    if (cache_) {
        cache_->Insert(file_number_, handle.offset, block);
    }
    return block;
}

std::unique_ptr<Iterator> TableReader::NewIterator() const {
    return std::make_unique<TableIterator>(shared_from_this(), NewBlockIterator(index_block_));
}

bool TableReader::KeyMayMatch(std::string_view user_key) const {
    return BloomFilterMayMatch(filter_, user_key);
}

bool TableReader::InKeyRange(std::string_view user_key) const {
    return user_key >= smallest_user_key_ && user_key <= largest_user_key_;
}

bool TableReader::EndsBefore(std::string_view user_key) const {
    return largest_user_key_ < user_key;
}

bool TableReader::StartsAtOrAfter(std::string_view user_key) const {
    return smallest_user_key_ >= user_key;
}

GetResult TableReader::Get(const LookupKey& key, std::string* value) const {
    // Cheap checks first, before any block is read: the file's key range,
    // then the bloom filter.
    const std::string_view user_key = key.user_key();

    if (!InKeyRange(user_key)) {
        return GetResult::kNotFound;
    }
    if (!KeyMayMatch(user_key)) {
        return GetResult::kNotFound;
    }

    auto it = NewIterator();

    it->Seek(key.internal_key());

    if (!it->Valid()) {
        return GetResult::kNotFound;
    }

    const InternalKeyView found(it->key());
    if (found.user_key() != key.user_key()) {
        return GetResult::kNotFound;
    }
    if (found.type() == ValueType::kDeletion) {
        return GetResult::kDeleted;
    }
    value->assign(it->value());
    return GetResult::kFound;
}

}  // namespace simplekv

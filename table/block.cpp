#include "table/block.h"

#include <algorithm>
#include <cassert>
#include <ranges>
#include <utility>

#include "simplekv/error.h"
#include "util/coding.h"
#include "db/dbformat.h"

namespace simplekv {

// ---------------------------------------------------------------- builder

void BlockBuilder::Reset() {
    buffer_.clear();
    offsets_.clear();
    finished_ = false;
}

std::size_t BlockBuilder::CurrentSizeEstimate() const {
    return buffer_.size() + (offsets_.size() + 1) * sizeof(std::uint32_t);
}

void BlockBuilder::Add(std::string_view key, std::string_view value) {
    assert(!finished_);

    offsets_.push_back(static_cast<std::uint32_t>(buffer_.size()));
    PutVarint32(&buffer_, static_cast<std::uint32_t>(key.size()));
    PutVarint32(&buffer_, static_cast<std::uint32_t>(value.size()));
    buffer_.append(key);
    buffer_.append(value);
}

std::string_view BlockBuilder::Finish() {
    for (const std::uint32_t offset : offsets_) {
        PutFixed32(&buffer_, offset);
    }
    PutFixed32(&buffer_, static_cast<std::uint32_t>(offsets_.size()));
    finished_ = true;
    return buffer_;
}

// ---------------------------------------------------------------- block

Block::Block(std::string contents) : data_(std::move(contents)) {
    constexpr std::size_t kU32 = sizeof(std::uint32_t);
    if (data_.size() < kU32) {
        throw CorruptionError("block: too small");
    }

    num_entries_ = DecodeFixed32(data_.data() + data_.size() - kU32);
    const std::size_t max_entries = (data_.size() - kU32) / kU32;

    if (num_entries_ > max_entries) {
        throw CorruptionError("block: bad entry count");
    }

    offsets_start_ = static_cast<std::uint32_t>(data_.size() - (1 + num_entries_) * kU32);
}

// ---------------------------------------------------------------- iterator

class BlockIterator final : public Iterator {
public:
    explicit BlockIterator(std::shared_ptr<const Block> block) :
        block_(std::move(block)),
        index_(block_->num_entries_) {}

    bool Valid() const override {
        return index_ < block_->num_entries_;
    }

    void SeekToFirst() override {
        index_ = 0;
    }

    void Seek(std::string_view target) override {
        // Binary search over entry indices for the first key >= target.
        const auto indices = std::views::iota(std::uint32_t{0}, block_->num_entries_);
        const auto it = std::ranges::lower_bound(indices, target, cmp_,
                                                 [this](std::uint32_t i) { return EntryAt(i).key; });
        index_ = static_cast<std::uint32_t>(it - indices.begin());
    }

    void Next() override {
        assert(Valid());
        ++index_;
    }

    // Decoded on every call. Both point straight into the block, which this
    // iterator keeps alive.
    std::string_view key() const override {
        assert(Valid());
        return EntryAt(index_).key;
    }
    std::string_view value() const override {
        assert(Valid());
        return EntryAt(index_).value;
    }

private:
    struct Entry {
        std::string_view key;
        std::string_view value;
    };

    // Trusts the bytes: a corrupt block is undefined behavior.
    // TODO(checksum): verify a per-block checksum when the block is read
    // (see table/format.h) instead of checking every entry.
    Entry EntryAt(std::uint32_t index) const {
        const std::string_view data = block_->data_;
        const std::uint32_t limit = block_->offsets_start_;
        const std::uint32_t offset =
            DecodeFixed32(data.data() + limit + index * sizeof(std::uint32_t));

        std::string_view in = data.substr(offset, limit - offset);
        std::uint32_t key_size = 0;
        std::uint32_t value_size = 0;
        GetVarint32(&in, &key_size);
        GetVarint32(&in, &value_size);
        return {in.substr(0, key_size), in.substr(key_size, value_size)};
    }

    std::shared_ptr<const Block> block_;
    std::uint32_t index_;  // current entry; == num_entries_ at end
    InternalKeyComparator cmp_;
};

std::unique_ptr<Iterator> NewBlockIterator(std::shared_ptr<const Block> block) {
    return std::make_unique<BlockIterator>(std::move(block));
}

}  // namespace simplekv

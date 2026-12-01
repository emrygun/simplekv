#include "table/table_builder.h"

#include <algorithm>
#include <cassert>
#include <stdexcept>

namespace simplekv {

TableBuilder::TableBuilder(const TableOptions& options, const std::string& path)
    : options_(options), file_(path), filter_(options.bloom_bits_per_key) {}

void TableBuilder::Add(std::string_view internal_key, std::string_view value) {
    assert(num_entries_ == 0 || InternalKeyComparator{}(last_key_, internal_key));

    const InternalKeyView ikey(internal_key);
    filter_.AddKey(ikey.user_key());
    max_seq_ = std::max(max_seq_, ikey.sequence());

    data_block_.Add(internal_key, value);
    last_key_.assign(internal_key);
    ++num_entries_;

    if (data_block_.CurrentSizeEstimate() >= options_.block_size) {
        FlushDataBlock();
    }
}

// Writes the current data block and adds "its last key -> its location" to
// the index. The last key is >= every key in the block and < every key in
// the next one, so the index can be binary searched.
void TableBuilder::FlushDataBlock() {
    if (data_block_.empty()) {
        return;
    }
    const BlockHandle handle = Write(data_block_.Finish());
    data_block_.Reset();

    std::string encoded_handle;
    handle.EncodeTo(&encoded_handle);
    index_block_.Add(last_key_, encoded_handle);
}

BlockHandle TableBuilder::Write(std::string_view block) {
    const BlockHandle handle{file_.size(), block.size()};
    file_.Append(block);
    return handle;
}

void TableBuilder::Finish() {
    if (num_entries_ == 0) {
        throw std::logic_error("TableBuilder::Finish on an empty table");
    }
    FlushDataBlock();

    Footer footer;
    footer.filter = Write(filter_.Finish());
    footer.index = Write(index_block_.Finish());
    footer.max_seq = max_seq_;
    std::string encoded;
    footer.EncodeTo(&encoded);
    file_.Append(encoded);

    file_.Sync();
    file_.Close();
}

}  // namespace simplekv

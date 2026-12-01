#ifndef SIMPLEKV_TABLE_TABLE_BUILDER_H
#define SIMPLEKV_TABLE_TABLE_BUILDER_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "simplekv/options.h"
#include "util/bloom.h"
#include "db/dbformat.h"
#include "util/file.h"
#include "table/block.h"
#include "table/format.h"

namespace simplekv {

// Writes one SST (layout in format.h). Used by flush, and later compaction.
//
//   TableBuilder b(options, path);
//   for (each internal key in order) b.Add(key, value);
//   b.Finish();
class TableBuilder {
public:
    // Creates (truncates) the file at path.
    TableBuilder(const TableOptions& options, const std::string& path);

    TableBuilder(const TableBuilder&) = delete;
    TableBuilder& operator=(const TableBuilder&) = delete;

    // Keys must be encoded internal keys in strictly increasing order.
    void Add(std::string_view internal_key, std::string_view value);

    // Writes the last data block, filter, index and footer, then fsyncs and
    // closes the file. Throws if nothing was added.
    void Finish();

    std::uint64_t NumEntries() const { return num_entries_; }
    // Bytes written so far; use it to cut compaction output into files.
    std::uint64_t FileSize() const { return file_.size(); }

private:
    void FlushDataBlock();
    BlockHandle Write(std::string_view block);

    const TableOptions options_;
    WritableFile file_;
    BlockBuilder data_block_;
    BlockBuilder index_block_;
    BloomFilterBuilder filter_;
    std::string last_key_;
    std::uint64_t num_entries_ = 0;
    SequenceNumber max_seq_ = 0;
};

}  // namespace simplekv

#endif  // SIMPLEKV_TABLE_TABLE_BUILDER_H

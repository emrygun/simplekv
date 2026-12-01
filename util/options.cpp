#include "simplekv/options.h"

#include <stdexcept>
#include <string>

namespace simplekv {

namespace {

void Require(bool ok, const std::string& message) {
    if (!ok) {
        throw std::invalid_argument("invalid options: " + message);
    }
}

}  // namespace

void MemTableOptions::Validate() const {
    Require(max_size > 0, "memtable.max_size must be > 0");
}

void TableOptions::Validate() const {
    Require(block_size > 0, "table.block_size must be > 0");
    Require(bloom_bits_per_key >= 1, "table.bloom_bits_per_key must be >= 1");
}

void CompactionOptions::Validate() const {
    Require(max_levels >= 1 && max_levels < kNumLevels,
            "compaction.max_levels must be in [1, " + std::to_string(kNumLevels - 1) + "]");
    Require(size_ratio_percent > 0, "compaction.size_ratio_percent must be > 0");
    Require(target_file_size > 0, "compaction.target_file_size must be > 0");
}

void DBOptions::Validate() const {
    memtable.Validate();
    table.Validate();
    compaction.Validate();
}

}  // namespace simplekv

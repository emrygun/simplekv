#ifndef SIMPLEKV_OPTIONS_H
#define SIMPLEKV_OPTIONS_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

#include "simplekv/types.h"

namespace simplekv {

struct MemTableOptions {
    // Soft size limit of one memtable in logical bytes; > 0.
    std::size_t max_size = 64 << 20;
    // Max memtables kept in memory, active + immutable.
    std::size_t max_memtables = 2;

    // Throws std::invalid_argument naming the first bad field.
    void Validate() const;
};

struct TableOptions {
    std::size_t block_size = 4096;  // a data block is closed once it reaches this; > 0
    int bloom_bits_per_key = 10;    // >= 1

    // Throws std::invalid_argument naming the first bad field.
    void Validate() const;
};

// Fixed number of levels, L0 included (LevelDB: kNumLevels). A DB has this
// many levels; compaction uses the first max_levels + 1 of them.
inline constexpr int kNumLevels = 7;

struct CompactionOptions {
    bool enabled = true;  // run automatically after background flushes

    std::size_t level0_file_num_compaction_trigger = 4;

    int max_levels = 3;  // levels below L0; 1 .. kNumLevels - 1
    int size_ratio_percent = 200;  // > 0

    // Compaction output is cut into files of about this size; > 0.
    std::uint64_t target_file_size = 2 << 20;

    // Throws std::invalid_argument naming the first bad field.
    void Validate() const;
};

struct DBOptions {
    MemTableOptions memtable;
    TableOptions table;
    std::size_t block_cache_capacity = 8 << 20;

    CompactionOptions compaction;

    // Flush immutable memtables and run compactions automatically, in a
    // background thread. Off: neither happens on its own; tests call Flush()
    // and MaybeCompact() themselves.
    bool background_flush_and_compaction = true;

    // Every write is logged to a WAL before it reaches the memtable. Off: the
    // log lives in the OS page cache, so writes survive a process crash but
    // not a power loss. On: fsync after every write, which survives both but
    // is much slower.
    bool wal_sync = true;

    // Checks every nested options struct. DB::Open calls it first and throws
    // std::invalid_argument before touching the disk.
    void Validate() const;
};

// Shared by DB::Get and DB::NewIterator.
struct ReadOptions {
    // Read as of this sequence number (see DB::GetSnapshot). The default reads
    // the latest data; an iterator pins it when it is created.
    SequenceNumber snapshot = kMaxSequenceNumber;

    // Iterator only; Get ignores them.
    std::optional<std::string> lower_bound;  // inclusive
    std::optional<std::string> upper_bound;  // exclusive
};

}  // namespace simplekv

#endif  // SIMPLEKV_OPTIONS_H

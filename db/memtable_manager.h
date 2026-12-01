#ifndef SIMPLEKV_DB_MEMTABLE_MANAGER_H
#define SIMPLEKV_DB_MEMTABLE_MANAGER_H

#include <cstddef>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "db/dbformat.h"
#include "db/memtable.h"
#include "db/sequence.h"
#include "db/wal.h"

namespace simplekv {
namespace memtable {

// Owns the in-memory part of the LSM: one active (mutable) memtable plus a
// list of immutable ones waiting to be flushed.
//
// RocksDB equivalent: ColumnFamilyData::mem_ (active) and imm_ (MemTableList),
// with DBImpl::SwitchMemtable doing the active -> immutable move.
//
// Thread-safe. TODO(concurrency): a single mutex serializes every Put/Get for now.
class MemTableManager {
public:
    // Memtable ids start at first_memtable_id and increase by one per memtable.
    // With a non-empty wal_dir, each memtable gets a write-ahead log
    // wal::FileName(wal_dir, id), and every write goes there first.
    MemTableManager(MemTableOptions options, std::shared_ptr<SequenceGenerator> seq,
                    std::uint64_t first_memtable_id = 1, std::string wal_dir = {},
                    bool wal_sync = false);

    MemTableManager(const MemTableManager&) = delete;
    MemTableManager& operator=(const MemTableManager&) = delete;

    // Each write gets a fresh sequence number, which is returned.
    SequenceNumber Put(std::string_view key, std::string_view value);
    SequenceNumber Delete(std::string_view key);  // writes a tombstone

    // Searches the active memtable, then immutables newest -> oldest. The
    // first memtable that knows the key wins, so a newer tombstone hides an
    // older value.
    GetResult Get(const LookupKey& key, std::string* value) const;

    std::size_t NumImmutable() const;

    // Last sequence number whose write is already in a memtable, so it is
    // safe to use as a snapshot (RocksDB: LastPublishedSequence). Taken under
    // the write lock: a seq that is allocated but not yet inserted is never
    // returned.
    SequenceNumber LastSequence() const;

    // Freezes the active memtable even if it is below max_size (mini-lsm:
    // force_freeze_memtable). Returns false and does nothing if it is empty.
    bool ForceFreeze();

    // Flush hand-off: the flusher takes the oldest immutable, writes it to an
    // SST, makes the SST visible to readers, and only then removes it here.
    // Returns nullptr if there is no immutable memtable.
    std::shared_ptr<MemTable> OldestImmutable() const;
    void RemoveImmutable(const std::shared_ptr<MemTable>& mem);

    // Consistent snapshot for readers: active first, then immutables newest ->
    // oldest. The shared_ptrs keep the memtables alive while they are read.
    std::vector<std::shared_ptr<MemTable>> GetMemTables() const;

    // A fresh file number for an SST that does not come from a memtable
    // (compaction output). Shares the counter with memtable ids, which are
    // the file numbers of flushed SSTs.
    std::uint64_t NewFileNumber();

private:
    SequenceNumber Write(ValueType type, std::string_view key, std::string_view value);

    // Freezes the active memtable and installs a fresh one. Caller holds mutex_.
    void SwitchMemTableLocked();
    // Opens the WAL of a new active memtable (no-op without a wal_dir).
    void OpenWal(std::uint64_t memtable_id);

    const MemTableOptions options_;
    const std::shared_ptr<SequenceGenerator> seq_;

    mutable std::mutex mutex_;
    std::uint64_t next_memtable_id_;
    std::shared_ptr<MemTable> active_;
    const std::string wal_dir_;  // empty: no WAL
    const bool wal_sync_;
    std::unique_ptr<wal::Writer> wal_;  // log of active_; null without a WAL
    std::list<std::shared_ptr<MemTable>> immutables_;  // newest at front
};

}  // namespace memtable
}  // namespace simplekv

#endif  // SIMPLEKV_DB_MEMTABLE_MANAGER_H

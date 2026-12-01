#ifndef SIMPLEKV_DB_DB_IMPL_H
#define SIMPLEKV_DB_DB_IMPL_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "db/compaction.h"
#include "simplekv/db.h"
#include "db/worker_thread.h"
#include "db/memtable_manager.h"
#include "db/sequence.h"
#include "table/block_cache.h"
#include "table/table.h"

namespace simplekv {

// The DB implementation.
//
// Layout on disk:
//   <path>/<file_number>.sst  flushed memtables (file number = memtable id)
//                             and compaction output
//   <path>/MANIFEST           "<level> <file_number>" per live SST; rewritten
//                             in full after every flush and compaction
//   <path>/<memtable_id>.wal  write-ahead log of a memtable that is not yet
//                             flushed; deleted once its SST is in the MANIFEST
class DBImpl final : public DB {
public:
    DBImpl(const DBOptions& options, std::string path);
    ~DBImpl() override;

    // DB interface.
    SequenceNumber Put(std::string_view key, std::string_view value) override;

    SequenceNumber Delete(std::string_view key) override;

    bool Get(std::string_view key, std::string* value, const ReadOptions& options) const override;

    std::unique_ptr<Iterator> NewIterator(ReadOptions options) const override;

    SequenceNumber GetSnapshot() const override;

    void Flush() override;


    bool ForceFreezeMemTable();

    bool FlushOldestImmutable();

    bool MaybeCompact();

    void Recover();

    void StartFlushAndCompactThread();

    std::size_t NumImmutableMemTables() const;

    std::size_t NumL0Files() const { 
        return NumFilesAtLevel(0);
    }

    std::size_t NumFilesAtLevel(int level) const;

private:
    // The set of live SSTs at one point in time.
    struct Version {
        std::array<std::vector<std::shared_ptr<TableReader>>, kNumLevels> levels;

        // Searches the SSTs, newest data first. Same contract as
        // MemTableManager::Get: kNotFound means no SST has the key.
        GetResult Get(const LookupKey& lookup, std::string* value) const;
    };

    // Flush.
    std::shared_ptr<TableReader> WriteLevel0Table(const memtable::MemTable& mem);

    // Flush-and-compact thread.
    // The background job: flushes every immutable memtable to L0, then runs
    // compactions until PickCompaction finds nothing to do.
    void FlushAndCompact();

    // Wakes the flush-and-compact thread when there is something to flush.
    void MaybeScheduleFlushAndCompact();

    // Versions & manifest.
    std::shared_ptr<const Version> CurrentVersion() const;
    void InstallVersion(std::shared_ptr<const Version> version);

    // Writes the manifest, then makes the version visible to readers.
    void WriteManifest(const Version& version) const;
    std::string TableFileName(std::uint64_t file_number) const;
    std::string ManifestFileName() const;


    SequenceNumber RecoverWals(Version* version, std::vector<std::uint64_t>* wal_numbers);

    void RunCompaction(const Version& base, CompactionTask task);
    std::vector<std::shared_ptr<TableReader>> WriteCompactionOutput(Iterator* input, bool drop_tombstones);

    // simplekv general options
    const DBOptions options_;
    const std::string path_;


    const std::shared_ptr<BlockCache> block_cache_;
    std::shared_ptr<SequenceGenerator> seq_;
    std::unique_ptr<memtable::MemTableManager> mem_;


    mutable std::mutex version_mutex_;  // guards current_version_ only
    std::shared_ptr<const Version> current_version_;


    std::mutex flush_compaction_mutex_;
    std::unique_ptr<WorkerThread> flush_and_compact_thread_;
};

}  // namespace simplekv

#endif  // SIMPLEKV_DB_DB_IMPL_H

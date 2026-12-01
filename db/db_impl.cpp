#include "db/db_impl.h"

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <utility>

#include "db/db_iter.h"
#include "db/wal.h"
#include "table/merging_iterator.h"
#include "table/concat_iterator.h"
#include "table/table_builder.h"

namespace simplekv {
namespace fs = std::filesystem;

// ---------------------------------------------------------------- open / close

std::unique_ptr<DB> DB::Open(const DBOptions& options, const std::string& path) {
    options.Validate();
    fs::create_directories(path);
    auto db = std::make_unique<DBImpl>(options, path);
    
    // Initialize db
    db->Recover();
    db->StartFlushAndCompactThread();

    return db;
}

DBImpl::DBImpl(const DBOptions& options, std::string path)
    : options_(options),
      path_(std::move(path)),
      block_cache_(std::make_shared<BlockCache>(options.block_cache_capacity)) {}

DBImpl::~DBImpl() {
    flush_and_compact_thread_.reset(); 
    if (!mem_) {
        return;  // Open() failed before the memtables existed
    }

    // The WAL already has everything; flushing on a clean shutdown just
    // spares the next Open a replay.
    try {
        Flush();
    } catch (const std::exception& e) {
        std::cerr << "simplekv: flush on close failed: " << e.what() << '\n';
    }
}

// ---------------------------------------------------------------- writes

SequenceNumber DBImpl::Put(std::string_view key, std::string_view value) {
    const SequenceNumber seq = mem_->Put(key, value);
    MaybeScheduleFlushAndCompact();
    return seq;
}

SequenceNumber DBImpl::Delete(std::string_view key) {
    const SequenceNumber seq = mem_->Delete(key);
    MaybeScheduleFlushAndCompact();
    return seq;
}

// ---------------------------------------------------------------- reads

// Read order matters. A flush first installs a version with the new SST and
// only then removes the memtable, so a reader that looks at the memtables
// first and the SSTs second always finds the data in at least one of them.

bool DBImpl::Get(std::string_view key, std::string* value, const ReadOptions& options) const {
    const LookupKey lookup(key, options.snapshot);

    // Check if memtable contains
    const GetResult mem_result = mem_->Get(lookup, value);
    if (mem_result != GetResult::kNotFound) {
        return mem_result == GetResult::kFound;
    }

    return CurrentVersion()->Get(lookup, value) == GetResult::kFound;
}

GetResult DBImpl::Version::Get(const LookupKey& lookup, std::string* value) const {
    const std::string_view key = lookup.user_key();

    // L0 files may overlap: check each one, newest file first.
    for (const auto& table : levels[0]) {
        const GetResult table_result = table->Get(lookup, value);
        if (table_result != GetResult::kNotFound) {
            return table_result;
        }
    }

    // L1+: files do not overlap, so binary search for the only one that can hold the key.
    for (std::size_t level = 1; level < levels.size(); ++level) {
        const auto& files = levels[level];

        const auto it = std::partition_point(
            files.begin(), 
            files.end(), 
            [&](const auto& t) { return t->EndsBefore(key); }
        );

        if (it == files.end()) {
            continue;
        }

        const GetResult table_result = (*it)->Get(lookup, value);
        if (table_result != GetResult::kNotFound) {
            return table_result;
        }
    }

    return GetResult::kNotFound;
}

std::unique_ptr<Iterator> DBImpl::NewIterator(ReadOptions options) const {
    // Without an explicit snapshot, pin the current one 
    // writes that land while the iterator is open stay invisible.
    if (options.snapshot == kMaxSequenceNumber) {
        options.snapshot = GetSnapshot();
    }
    const auto in_range = [&](const std::shared_ptr<TableReader>& table) {
        // Skip files entirely outside [lower_bound, upper_bound); upper is
        // exclusive, and a missing bound does not limit that side.
        return !(options.lower_bound && table->EndsBefore(*options.lower_bound)) &&
               !(options.upper_bound && table->StartsAtOrAfter(*options.upper_bound));
    };

    std::vector<std::unique_ptr<Iterator>> children;
    for (const auto& mem : mem_->GetMemTables()) {
        children.push_back(mem->NewIterator());
    }
    const auto version = CurrentVersion();
    for (const auto& table : version->levels[0]) {
        if (in_range(table)) {
            children.push_back(table->NewIterator());
        }
    }
    // L1+: one child per level; its files are read one after another. The
    // files are sorted, so the ones in range stay sorted.
    for (std::size_t level = 1; level < version->levels.size(); ++level) {
        std::vector<std::shared_ptr<TableReader>> tables;
        std::ranges::copy_if(version->levels[level], std::back_inserter(tables), in_range);
        if (!tables.empty()) {
            children.push_back(NewConcatIterator(std::move(tables)));
        }
    }
    return NewDBIterator(NewMergingIterator(std::move(children)), std::move(options));
}

SequenceNumber DBImpl::GetSnapshot() const { return mem_->LastSequence(); }

// ---------------------------------------------------------------- flush

void DBImpl::Flush() {
    mem_->ForceFreeze();
    while (FlushOldestImmutable()) {
    }
}

bool DBImpl::FlushOldestImmutable() {
    std::lock_guard lock(flush_compaction_mutex_);

    const std::shared_ptr<memtable::MemTable> imm = mem_->OldestImmutable();
    if (!imm) {
        return false;
    }

    auto version = std::make_shared<Version>(*CurrentVersion());
    auto& l0 = version->levels[0];

    l0.insert(l0.begin(), WriteLevel0Table(*imm));
    InstallVersion(std::move(version));
    mem_->RemoveImmutable(imm);  // only after the SST is visible

    // Only now is the log redundant: the manifest lists the SST.
    fs::remove(wal::FileName(path_, imm->id()));
    return true;
}

std::shared_ptr<TableReader> DBImpl::WriteLevel0Table(const memtable::MemTable& mem) {
    // Write to a temp name and rename, so a crash never leaves a half-written
    // file that Recover would pick up.
    const std::string path = TableFileName(mem.id());
    const std::string tmp = path + ".tmp";
    {
        TableBuilder builder(options_.table, tmp);
        auto it = mem.NewIterator();
        for (it->SeekToFirst(); it->Valid(); it->Next()) {
            builder.Add(it->key(), it->value());
        }
        builder.Finish();
    }
    fs::rename(tmp, path);
    SyncDirectory(path_);
    return TableReader::Open(path, mem.id(), block_cache_);
}

bool DBImpl::ForceFreezeMemTable() {
    return mem_->ForceFreeze();
}

// ---------------------------------------------------------------- flush-and-compact thread

void DBImpl::StartFlushAndCompactThread() {
    if (!options_.background_flush_and_compaction) {
        return;
    }
    flush_and_compact_thread_ = std::make_unique<WorkerThread>([this] { FlushAndCompact(); });
}

void DBImpl::FlushAndCompact() {
    while (FlushOldestImmutable()) {
    }
    if (options_.compaction.enabled) {
        while (MaybeCompact()) {
        }
    }
}

void DBImpl::MaybeScheduleFlushAndCompact() {
    if (flush_and_compact_thread_ && mem_->NumImmutable() > 0) {
        flush_and_compact_thread_->Schedule();
    }
}

// ---------------------------------------------------------------- versions & manifest

std::shared_ptr<const DBImpl::Version> DBImpl::CurrentVersion() const {
    std::lock_guard lock(version_mutex_);
    return current_version_;
}

void DBImpl::InstallVersion(std::shared_ptr<const Version> version) {
    WriteManifest(*version);
    std::lock_guard lock(version_mutex_);
    current_version_ = std::move(version);
}

// Rewrites the whole manifest: tmp file, fsync, rename. A crash leaves
// either the old or the new manifest, never a half-written one.
void DBImpl::WriteManifest(const Version& version) const {
    std::string contents;
    for (std::size_t level = 0; level < version.levels.size(); ++level) {
        for (const auto& table : version.levels[level]) {
            contents += std::to_string(level) + " " + std::to_string(table->file_number()) + "\n";
        }
    }
    const std::string tmp = ManifestFileName() + ".tmp";
    {
        WritableFile file(tmp);
        file.Append(contents);
        file.Sync();
        file.Close();
    }
    fs::rename(tmp, ManifestFileName());
    SyncDirectory(path_);
}

std::string DBImpl::TableFileName(std::uint64_t file_number) const {
    char name[32];
    std::snprintf(name, sizeof(name), "%06" PRIu64 ".sst", file_number);
    return (fs::path(path_) / name).string();
}

std::string DBImpl::ManifestFileName() const { return (fs::path(path_) / "MANIFEST").string(); }

// ---------------------------------------------------------------- stats (tests)

std::size_t DBImpl::NumImmutableMemTables() const { return mem_->NumImmutable(); }

std::size_t DBImpl::NumFilesAtLevel(int level) const {
    const auto version = CurrentVersion();
    const auto i = static_cast<std::size_t>(level);
    return i < version->levels.size() ? version->levels[i].size() : 0;
}

}  // namespace simplekv

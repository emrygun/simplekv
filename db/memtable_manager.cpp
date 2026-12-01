#include "db/memtable_manager.h"

#include <utility>

namespace simplekv {
namespace memtable {

MemTableManager::MemTableManager(MemTableOptions options, std::shared_ptr<SequenceGenerator> seq,
                                 std::uint64_t first_memtable_id, std::string wal_dir,
                                 bool wal_sync)
    : options_(options),
      seq_(std::move(seq)),
      next_memtable_id_(first_memtable_id + 1),
      active_(std::make_shared<MemTable>(first_memtable_id)),
      wal_dir_(std::move(wal_dir)),
      wal_sync_(wal_sync) {
    OpenWal(first_memtable_id);
}

void MemTableManager::OpenWal(std::uint64_t memtable_id) {
    if (!wal_dir_.empty()) {
        wal_ = std::make_unique<wal::Writer>(wal::FileName(wal_dir_, memtable_id), wal_sync_);
    }
}

SequenceNumber MemTableManager::Put(std::string_view key, std::string_view value) {
    return Write(ValueType::kValue, key, value);
}

SequenceNumber MemTableManager::Delete(std::string_view key) {
    return Write(ValueType::kDeletion, key, {});
}

SequenceNumber MemTableManager::Write(ValueType type, std::string_view key,
                                      std::string_view value) {
    std::lock_guard lock(mutex_);
    // Check before inserting, like RocksDB's PreprocessWrite. Soft limit: the
    // write that crosses max_size still lands in the old memtable.
    if (active_->LogicalBytes() >= options_.max_size) {
        SwitchMemTableLocked();
    }
    // Allocating under the same lock keeps seq order == insertion order ==
    // WAL order.
    const SequenceNumber seq = seq_->Allocate();
    // Log first: nothing becomes visible in the memtable that a crash could
    // lose.
    if (wal_) {
        wal_->AddRecord(seq, type, key, value);
    }
    active_->Add(seq, type, key, value);
    return seq;
}

void MemTableManager::SwitchMemTableLocked() {
    if (1 + immutables_.size() >= options_.max_memtables) {
        // TODO(stall): For now we go over the limit; the DB's flush thread catches up.
    }
    active_->MarkImmutable();
    immutables_.push_front(std::move(active_));
    if (wal_) {
        wal_->Close();  // the file stays until the memtable is flushed
    }
    const std::uint64_t id = next_memtable_id_++;
    active_ = std::make_shared<MemTable>(id);
    OpenWal(id);
}

SequenceNumber MemTableManager::LastSequence() const {
    std::lock_guard lock(mutex_);
    return seq_->LastSequence();
}

bool MemTableManager::ForceFreeze() {
    std::lock_guard lock(mutex_);
    if (active_->IsEmpty()) {
        return false;
    }
    SwitchMemTableLocked();
    return true;
}

std::shared_ptr<MemTable> MemTableManager::OldestImmutable() const {
    std::lock_guard lock(mutex_);
    return immutables_.empty() ? nullptr : immutables_.back();
}

void MemTableManager::RemoveImmutable(const std::shared_ptr<MemTable>& mem) {
    std::lock_guard lock(mutex_);
    immutables_.remove(mem);
}

std::vector<std::shared_ptr<MemTable>> MemTableManager::GetMemTables() const {
    std::lock_guard lock(mutex_);
    std::vector<std::shared_ptr<MemTable>> out;
    out.reserve(1 + immutables_.size());
    out.push_back(active_);
    out.insert(out.end(), immutables_.begin(), immutables_.end());
    return out;
}

GetResult MemTableManager::Get(const LookupKey& key, std::string* value) const {
    std::lock_guard lock(mutex_);
    if (const GetResult r = active_->Get(key, value); r != GetResult::kNotFound) {
        return r;
    }
    for (const auto& imm : immutables_) {
        if (const GetResult r = imm->Get(key, value); r != GetResult::kNotFound) {
            return r;
        }
    }
    return GetResult::kNotFound;
}

std::uint64_t MemTableManager::NewFileNumber() {
    std::lock_guard lock(mutex_);
    return next_memtable_id_++;
}

std::size_t MemTableManager::NumImmutable() const {
    std::lock_guard lock(mutex_);
    return immutables_.size();
}

}  // namespace memtable
}  // namespace simplekv

// DB compaction. 
// The policy, which levels to compact, is in compaction.h; this file does the work.

#include <filesystem>
#include <string>
#include <utility>

#include "db/db_impl.h"
#include "table/merging_iterator.h"
#include "table/concat_iterator.h"
#include "table/table_builder.h"

namespace simplekv {
namespace fs = std::filesystem;

bool DBImpl::MaybeCompact() {
    // Holding this blocks flushes, so current_version_ cannot change under us.
    std::lock_guard lock(flush_compaction_mutex_);
    const auto base = CurrentVersion();

    std::vector<std::size_t> files_per_level;
    for (const auto& level : base->levels) {
        files_per_level.push_back(level.size());
    }
    const auto task = PickCompaction(options_.compaction, files_per_level);
    if (!task) {
        return false;
    }
    RunCompaction(*base, *task);
    return true;
}

void DBImpl::RunCompaction(const Version& base, CompactionTask task) {
    const auto upper_level = static_cast<std::size_t>(task.upper_level);
    const auto lower_level = static_cast<std::size_t>(task.lower_level);
    const auto& upper = base.levels[upper_level];
    const auto& lower = base.levels[lower_level];

    // 1. One sorted stream over every input file. L0 files overlap, so each
    //    is its own child; a level >= 1 is read as one concatenated stream.
    std::vector<std::unique_ptr<Iterator>> children;
    if (upper_level == 0) {
        for (const auto& table : upper) {
            children.push_back(table->NewIterator());
        }
    } else {
        children.push_back(NewConcatIterator(upper));
    }
    children.push_back(NewConcatIterator(lower));
    auto input = NewMergingIterator(std::move(children));

    // 2. A tombstone hides older values of its key. It can be dropped only
    //    when no level below the output could still hold such a value.
    bool bottommost = true;
    for (std::size_t level = lower_level + 1; level < base.levels.size(); ++level) {
        bottommost = bottommost && base.levels[level].empty();
    }
    auto outputs = WriteCompactionOutput(input.get(), bottommost);

    // 3. New version: upper level emptied, lower level replaced by the output.
    auto version = std::make_shared<Version>(base);
    version->levels[upper_level].clear();
    version->levels[lower_level] = std::move(outputs);
    InstallVersion(std::move(version));

    // 4. The manifest no longer lists the inputs. Readers that still use them
    //    keep their open file descriptors, so deleting the files is safe.
    for (const auto* files : {&upper, &lower}) {
        for (const auto& table : *files) {
            fs::remove(TableFileName(table->file_number()));
        }
    }
}

std::vector<std::shared_ptr<TableReader>> DBImpl::WriteCompactionOutput(Iterator* input,
                                                                    bool drop_tombstones) {
    std::vector<std::shared_ptr<TableReader>> outputs;
    std::unique_ptr<TableBuilder> builder;
    std::uint64_t file_number = 0;

    const auto finish_file = [&] {
        builder->Finish();
        builder.reset();
        const std::string path = TableFileName(file_number);
        fs::rename(path + ".tmp", path);
        outputs.push_back(TableReader::Open(path, file_number, block_cache_));
    };

    std::string last_user_key;
    bool has_last_user_key = false;
    for (input->SeekToFirst(); input->Valid(); input->Next()) {
        const InternalKeyView ikey(input->key());

        // Versions of a key arrive newest first: keep the newest, drop the rest.
        // TODO(snapshot): an older version is still needed if a snapshot
        // taken before the newest one is in use; RocksDB keeps one version
        // per live snapshot. Iterators are fine (they hold the old files),
        // but Get with an old snapshot after a compaction is not.
        if (has_last_user_key && ikey.user_key() == last_user_key) {
            continue;
        }
        last_user_key.assign(ikey.user_key());
        has_last_user_key = true;

        if (drop_tombstones && ikey.type() == ValueType::kDeletion) {
            continue;
        }

        if (!builder) {
            file_number = mem_->NewFileNumber();
            builder = std::make_unique<TableBuilder>(options_.table,
                                                     TableFileName(file_number) + ".tmp");
        }
        builder->Add(input->key(), input->value());

        // Each user key is written once, so cutting here never splits the
        // versions of a key across two files.
        if (builder->FileSize() >= options_.compaction.target_file_size) {
            finish_file();
        }
    }
    if (builder) {
        finish_file();
    }
    SyncDirectory(path_);
    return outputs;
}

}  // namespace simplekv

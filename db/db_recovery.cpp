// DB recovery (RocksDB: db_impl_open.cc). Runs once in DB::Open and brings
// what is on disk back to a state that accepts writes: drops files from
// work that did not finish, loads the SSTs the MANIFEST lists, and replays
// the WALs of memtables that never reached an SST.

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <utility>

#include "db/db_impl.h"
#include "simplekv/error.h"
#include "db/wal.h"

namespace simplekv {
namespace fs = std::filesystem;

namespace {

constexpr std::string_view kSstSuffix = ".sst";
constexpr std::string_view kWalSuffix = ".wal";

// Parses "<digits><suffix>"; returns false for anything else.
bool ParseFileNumber(std::string_view name, std::string_view suffix, std::uint64_t* number) {
    if (!name.ends_with(suffix)) {
        return false;
    }
    name.remove_suffix(suffix.size());

    const char* end = name.data() + name.size();
    const auto [ptr, ec] = std::from_chars(name.data(), end, *number);
    return ec == std::errc{} && ptr == end;
}

// MANIFEST lines are "<level> <file_number>". Returns file number -> level.
std::map<std::uint64_t, int> ReadManifest(const std::string& path) {
    std::ifstream in(path);
    std::map<std::uint64_t, int> files;
    int level = 0;
    std::uint64_t number = 0;
    while (in >> level >> number) {
        files[number] = level;
    }
    if (!in.eof()) {
        throw CorruptionError("manifest: bad line", path);
    }
    return files;
}

}  // namespace

void DBImpl::Recover() {
    // Which SSTs are live, and at which level. A directory without a
    // MANIFEST (created before manifests existed) has every *.sst in L0.
    const bool has_manifest = fs::exists(ManifestFileName());
    std::map<std::uint64_t, int> live;
    if (has_manifest) {
        live = ReadManifest(ManifestFileName());
    }

    auto version = std::make_shared<Version>();
    std::uint64_t max_file_number = 0;
    SequenceNumber max_seq = 0;
    std::size_t num_loaded = 0;

    for (const auto& entry : fs::directory_iterator(path_)) {
        const std::string name = entry.path().filename().string();
        if (name.ends_with(".tmp")) {
            fs::remove(entry.path());  // a flush, compaction or manifest write that did not finish
            continue;
        }
        std::uint64_t number = 0;
        if (!entry.is_regular_file() || !ParseFileNumber(name, kSstSuffix, &number)) {
            continue;
        }
        max_file_number = std::max(max_file_number, number);
        int level = 0;
        if (has_manifest) {
            const auto it = live.find(number);
            if (it == live.end()) {
                // Written by a flush or compaction that crashed before its
                // manifest update, or an input of a finished compaction.
                fs::remove(entry.path());
                continue;
            }
            level = it->second;
        }
        if (level < 0 || level >= kNumLevels) {
            throw CorruptionError("manifest: level out of range for " + name, ManifestFileName());
        }
        auto table = TableReader::Open(entry.path().string(), number, block_cache_);
        max_seq = std::max(max_seq, table->max_sequence());
        version->levels[static_cast<std::size_t>(level)].push_back(std::move(table));
        ++num_loaded;
    }
    if (num_loaded != live.size() && has_manifest) {
        throw CorruptionError("manifest: lists an SST that does not exist", ManifestFileName());
    }

    // Writes that were only in memtables when the DB went down.
    std::vector<std::uint64_t> wal_numbers;
    max_seq = std::max(max_seq, RecoverWals(version.get(), &wal_numbers));
    for (const std::uint64_t number : wal_numbers) {
        max_file_number = std::max(max_file_number, number);
    }

    auto& l0 = version->levels[0];
    std::sort(l0.begin(), l0.end(), [](const auto& a, const auto& b) {
        return a->file_number() > b->file_number();
    });
    for (std::size_t i = 1; i < version->levels.size(); ++i) {
        auto& files = version->levels[i];
        std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) {
            return a->smallest_user_key() < b->smallest_user_key();
        });
    }
    InstallVersion(std::move(version));
    // The recovered data is in SSTs the manifest lists, so the logs can go. A
    // crash before this point replays them again: the recovered SSTs are not
    // in the old manifest yet, so the next Recover deletes them first.
    for (const std::uint64_t number : wal_numbers) {
        fs::remove(wal::FileName(path_, number));
    }

    // Continue numbering after what is on disk.
    seq_ = std::make_shared<SequenceGenerator>(max_seq);
    mem_ = std::make_unique<memtable::MemTableManager>(options_.memtable, seq_,
                                                       max_file_number + 1, path_,
                                                       options_.wal_sync);
}

SequenceNumber DBImpl::RecoverWals(Version* version, std::vector<std::uint64_t>* wal_numbers) {
    for (const auto& entry : fs::directory_iterator(path_)) {
        std::uint64_t number = 0;
        if (entry.is_regular_file() &&
            ParseFileNumber(entry.path().filename().string(), kWalSuffix, &number)) {
            wal_numbers->push_back(number);
        }
    }
    std::sort(wal_numbers->begin(), wal_numbers->end());

    std::set<std::uint64_t> live_tables;
    for (const auto& level : version->levels) {
        for (const auto& table : level) {
            live_tables.insert(table->file_number());
        }
    }

    SequenceNumber max_seq = 0;
    for (const std::uint64_t number : *wal_numbers) {
        if (live_tables.contains(number)) {
            continue;  // flushed, but the crash came before the log was deleted
        }
        memtable::MemTable mem(number);
        wal::Replay(wal::FileName(path_, number), [&](const wal::Record& r) {
            mem.Add(r.seq, r.type, r.key, r.value);
            max_seq = std::max(max_seq, r.seq);
        });
        if (!mem.IsEmpty()) {
            version->levels[0].push_back(WriteLevel0Table(mem));
        }
    }
    return max_seq;
}

}  // namespace simplekv

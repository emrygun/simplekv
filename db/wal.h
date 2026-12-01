#ifndef SIMPLEKV_DB_WAL_H
#define SIMPLEKV_DB_WAL_H

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

#include "db/dbformat.h"
#include "util/file.h"

namespace simplekv {
namespace wal {

// Write-ahead log: one file per memtable, named after the memtable id
// (mini-lsm does the same; LevelDB: log_writer.h / log_reader.h). Every write
// is appended here before it goes into the memtable, so a crash loses nothing
// that a reader could have seen. The file is deleted once its memtable is in
// an SST listed in the MANIFEST.
//
// Record layout:
//   fixed32 checksum | fixed32 payload_len | payload
//   payload = fixed64(seq << 8 | type) | lenprefixed(key) | lenprefixed(value)
// checksum = MurmurHash3_32 over payload_len and payload.

std::string FileName(const std::string& dir, std::uint64_t number);

class Writer {
public:
    // Creates (or truncates) the file. With sync, every record is fsynced.
    Writer(const std::string& path, bool sync);

    Writer(const Writer&) = delete;
    Writer& operator=(const Writer&) = delete;

    void AddRecord(SequenceNumber seq, ValueType type,
                   std::string_view key, std::string_view value);
    void Close() { file_.Close(); }

private:
    WritableFile file_;
    const bool sync_;
};

struct Record {
    SequenceNumber seq;
    ValueType type;
    std::string_view key;
    std::string_view value;
};

// Calls fn for each intact record, in write order. Stops at the first
// truncated or corrupt record: a crash mid-append leaves a torn tail, and
// everything before it is still valid. Returns the number of records read.
std::size_t Replay(const std::string& path, const std::function<void(const Record&)>& fn);

}  // namespace wal
}  // namespace simplekv

#endif  // SIMPLEKV_DB_WAL_H

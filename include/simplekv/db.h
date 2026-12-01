#ifndef SIMPLEKV_DB_H
#define SIMPLEKV_DB_H

#include <memory>
#include <string>
#include <string_view>

#include "simplekv/iterator.h"
#include "simplekv/options.h"
#include "simplekv/types.h"

namespace simplekv {

class DB {
public:
    static std::unique_ptr<DB> Open(const DBOptions& options, const std::string& path);

    DB() = default;
    virtual ~DB() = default;

    DB(const DB&) = delete;
    DB& operator=(const DB&) = delete;

    virtual SequenceNumber Put(std::string_view key, std::string_view value) = 0;
    virtual SequenceNumber Delete(std::string_view key) = 0;

    // Returns false if the key does not exist or is deleted.
    virtual bool Get(std::string_view key, std::string* value, const ReadOptions& options = {}) const = 0;

    // Merged view of memtables and SSTs within options' bounds; call
    // Seek/SeekToFirst first. key() is a user key.
    virtual std::unique_ptr<Iterator> NewIterator(ReadOptions options = {}) const = 0;

    // Sequence number to pass as a snapshot.
    virtual SequenceNumber GetSnapshot() const = 0;

    // Freezes the active memtable and flushes every immutable one to SSTs.
    // Writes are already durable through the WAL; flushing only shortens
    // the log replay on the next Open.
    virtual void Flush() = 0;
};

}  // namespace simplekv

#endif  // SIMPLEKV_DB_H

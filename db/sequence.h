#ifndef SIMPLEKV_DB_SEQUENCE_H
#define SIMPLEKV_DB_SEQUENCE_H

#include <atomic>
#include <cstdint>

#include "db/dbformat.h"

namespace simplekv {

// Hands out sequence numbers for writes, lock-free on a single atomic
// counter. Modeled on RocksDB's VersionSet::LastSequence /
// FetchAddLastAllocatedSequence.
// Seq 0 means "nothing written yet"; the first write gets 1.
class SequenceGenerator {
public:
    explicit SequenceGenerator(SequenceNumber last = 0) : last_(last) {}

    SequenceGenerator(const SequenceGenerator&) = delete;
    SequenceGenerator& operator=(const SequenceGenerator&) = delete;

    // Reserves `count` consecutive sequence numbers and returns the first one.
    SequenceNumber Allocate(std::uint64_t count = 1) {
        // fetch_add returns the previous last; our range starts right after it.
        return last_.fetch_add(count, std::memory_order_relaxed) + 1;
    }

    // Last sequence number handed out (0 if none).
    SequenceNumber LastSequence() const { return last_.load(std::memory_order_relaxed); }

    // Resets the counter, e.g. after recovering from a WAL/manifest.
    void SetLastSequence(SequenceNumber seq) { last_.store(seq, std::memory_order_relaxed); }

private:
    std::atomic<SequenceNumber> last_;
};

}  // namespace simplekv

#endif  // SIMPLEKV_DB_SEQUENCE_H

#ifndef SIMPLEKV_TABLE_MERGING_ITERATOR_H
#define SIMPLEKV_TABLE_MERGING_ITERATOR_H

#include <memory>
#include <vector>

#include "simplekv/iterator.h"

namespace simplekv {

// Merges sorted internal iterators into one sorted stream (mini-lsm:
// MergeIterator + TwoMergeIterator; RocksDB: MergingIterator).
//
// Pass children newest source first. Internal keys carry a seq, so the same
// key normally never appears twice; if it does (a memtable that is being
// flushed and its SST are both visible for a moment), the newer child wins
// the tie and the DB iterator skips the duplicate.
std::unique_ptr<Iterator> NewMergingIterator(std::vector<std::unique_ptr<Iterator>> children);

}  // namespace simplekv

#endif  // SIMPLEKV_TABLE_MERGING_ITERATOR_H

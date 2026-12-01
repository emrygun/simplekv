#ifndef SIMPLEKV_TABLE_CONCAT_ITERATOR_H
#define SIMPLEKV_TABLE_CONCAT_ITERATOR_H

#include <memory>
#include <vector>

#include "simplekv/iterator.h"
#include "table/table.h"

namespace simplekv {

// Iterates several SSTs as one sorted stream by reading them one after
// another (mini-lsm: SstConcatIterator; RocksDB: LevelIterator).
//
// Only correct when the files do not overlap and are sorted by key, as in a
// level >= 1. Overlapping files (L0, memtables) need a MergingIterator.
// Opens one table iterator at a time.
std::unique_ptr<Iterator> NewConcatIterator(std::vector<std::shared_ptr<TableReader>> tables);

}  // namespace simplekv

#endif  // SIMPLEKV_TABLE_CONCAT_ITERATOR_H

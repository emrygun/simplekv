#ifndef SIMPLEKV_DB_COMPACTION_H
#define SIMPLEKV_DB_COMPACTION_H

#include <cstddef>
#include <optional>
#include <vector>

#include "simplekv/options.h"

namespace simplekv {

// Simple leveled compaction.
//
// Rules, checked from the top down; the first one that fires wins:
//   - L0 -> L1 when L0 has >= level0_file_num_compaction_trigger files.
//   - Li -> Li+1 when Li+1 is "too small" compared to Li:
//       files(Li+1) / files(Li) < size_ratio_percent / 100
//     (L0 has to pass this check too.)
// 
// A compaction always takes *all* files of both levels and replaces the
// lower level with its output. Simple, but it rewrites the whole lower level
// each time
struct CompactionTask {
    int upper_level;  // inputs: every file of upper_level ...
    int lower_level;  // ... and of lower_level, which gets the output
};

// files_per_level[i] = number of files at level i; size is at least
// max_levels + 1 (the DB passes all kNumLevels).
std::optional<CompactionTask> PickCompaction(const CompactionOptions& options,
                                             const std::vector<std::size_t>& files_per_level);

}  // namespace simplekv

#endif  // SIMPLEKV_DB_COMPACTION_H

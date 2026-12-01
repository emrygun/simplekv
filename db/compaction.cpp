#include "db/compaction.h"

namespace simplekv {

std::optional<CompactionTask> PickCompaction(const CompactionOptions& options,
                                             const std::vector<std::size_t>& files_per_level) {
    for (int upper = 0; upper < options.max_levels; ++upper) {
        const std::size_t upper_files = files_per_level[static_cast<std::size_t>(upper)];
        const std::size_t lower_files = files_per_level[static_cast<std::size_t>(upper + 1)];
        if (upper_files == 0) {
            continue;
        }
        if (upper == 0 && upper_files < options.level0_file_num_compaction_trigger) {
            continue;
        }
        // lower / upper < ratio, in integers.
        if (lower_files * 100 < upper_files * static_cast<std::size_t>(options.size_ratio_percent)) {
            return CompactionTask{upper, upper + 1};
        }
    }
    return std::nullopt;
}

}  // namespace simplekv

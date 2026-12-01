#ifndef SIMPLEKV_ERROR_H
#define SIMPLEKV_ERROR_H

#include <stdexcept>
#include <string>
#include <string_view>

namespace simplekv {

// A file on disk is not in the format simplekv wrote: a torn write, a bug,
// or bit rot. Thrown by DB::Open (MANIFEST, SSTs) and by reads that hit a
// bad block.
class CorruptionError : public std::runtime_error {
public:
    // what: which part is broken, e.g. "table: bad footer".
    // file: the file it was found in, if known.
    explicit CorruptionError(std::string_view what, std::string_view file = {})
        : std::runtime_error(Message(what, file)) {}

private:
    static std::string Message(std::string_view what, std::string_view file) {
        std::string message = "corruption: " + std::string(what);
        if (!file.empty()) {
            message += " (" + std::string(file) + ")";
        }
        return message;
    }
};

}  // namespace simplekv

#endif  // SIMPLEKV_ERROR_H

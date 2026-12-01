#ifndef SIMPLEKV_TESTS_TEST_UTIL_H
#define SIMPLEKV_TESTS_TEST_UTIL_H

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <unistd.h>

#include "db/dbformat.h"
#include "simplekv/iterator.h"

namespace simplekv::test {

inline std::string IKey(std::string_view user_key, SequenceNumber seq,
                        ValueType type = ValueType::kValue) {
    std::string out;
    AppendInternalKey(&out, user_key, seq, type);
    return out;
}

// Zero-padded so lexicographic order == numeric order.
inline std::string NumKey(int i) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "key%06d", i);
    return buf;
}

// Collects (key, value) pairs from the iterator's current position to the end.
inline std::vector<std::pair<std::string, std::string>> Drain(Iterator* it) {
    std::vector<std::pair<std::string, std::string>> out;
    for (; it->Valid(); it->Next()) {
        out.emplace_back(std::string(it->key()), std::string(it->value()));
    }
    return out;
}

// A fresh directory under the system temp dir, removed on destruction.
class TempDir {
public:
    TempDir() {
        static std::atomic<int> counter{0};
        path_ = std::filesystem::temp_directory_path() /
                ("simplekv_test_" + std::to_string(::getpid()) + "_" + std::to_string(counter++));
        std::filesystem::remove_all(path_);
        std::filesystem::create_directories(path_);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    std::string path() const { return path_.string(); }
    std::string file(std::string_view name) const { return (path_ / name).string(); }

private:
    std::filesystem::path path_;
};

}  // namespace simplekv::test

#endif  // SIMPLEKV_TESTS_TEST_UTIL_H

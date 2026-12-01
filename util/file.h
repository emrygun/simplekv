#ifndef SIMPLEKV_UTIL_FILE_H
#define SIMPLEKV_UTIL_FILE_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace simplekv {

// Thin POSIX wrappers. 
// Errors are reported by throwing std::system_error.
class WritableFile {
public:
    // Creates or truncates the file.
    explicit WritableFile(const std::string& path);
    ~WritableFile();

    WritableFile(const WritableFile&) = delete;
    WritableFile& operator=(const WritableFile&) = delete;

    void Append(std::string_view data);
    void Sync();
    void Close();

    std::uint64_t size() const {
        return size_;
    }

private:
    std::string path_;
    int fd_ = -1;
    std::uint64_t size_ = 0;
};

class RandomAccessFile {
public:
    explicit RandomAccessFile(const std::string& path);
    ~RandomAccessFile();

    RandomAccessFile(const RandomAccessFile&) = delete;
    RandomAccessFile& operator=(const RandomAccessFile&) = delete;

    // Reads exactly n bytes at offset (pread: safe from many threads).
    std::string Read(std::uint64_t offset, std::size_t n) const;

    std::uint64_t size() const {
        return size_;
    }

private:
    std::string path_;
    int fd_ = -1;
    std::uint64_t size_ = 0;
};

// fsyncs a directory, making a create or rename inside it durable.
void SyncDirectory(const std::string& path);

}  // namespace simplekv

#endif  // SIMPLEKV_UTIL_FILE_H

#include "util/file.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <system_error>

namespace simplekv {

// ---------------------------------------------------------------- writable

WritableFile::WritableFile(const std::string& path)
    : path_(path), fd_(::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644)) {
    if (fd_ < 0) {
        throw std::system_error(errno, std::generic_category(), "open " + path_);
    }
}

WritableFile::~WritableFile() {
    if (fd_ >= 0) {
        ::close(fd_);
    }
}

void WritableFile::Append(std::string_view data) {
    while (!data.empty()) {
        const ssize_t n = ::write(fd_, data.data(), data.size());
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            throw std::system_error(errno, std::generic_category(), "write " + path_);
        }
        data.remove_prefix(static_cast<std::size_t>(n));
        size_ += static_cast<std::uint64_t>(n);
    }
}

void WritableFile::Sync() {
    if (::fsync(fd_) != 0) {
        throw std::system_error(errno, std::generic_category(), "fsync " + path_);
    }
}

void WritableFile::Close() {
    if (fd_ >= 0) {
        const int rc = ::close(fd_);
        fd_ = -1;
        if (rc != 0) {
            throw std::system_error(errno, std::generic_category(), "close " + path_);
        }
    }
}

// ---------------------------------------------------------------- random access

RandomAccessFile::RandomAccessFile(const std::string& path)
    : path_(path), fd_(::open(path.c_str(), O_RDONLY | O_CLOEXEC)) {
    if (fd_ < 0) {
        throw std::system_error(errno, std::generic_category(), "open " + path_);
    }
    struct stat st {};
    if (::fstat(fd_, &st) != 0) {
        const int saved = errno;
        ::close(fd_);
        errno = saved;
        throw std::system_error(errno, std::generic_category(), "fstat " + path_);
    }
    size_ = static_cast<std::uint64_t>(st.st_size);
}

RandomAccessFile::~RandomAccessFile() {
    if (fd_ >= 0) {
        ::close(fd_);
    }
}

std::string RandomAccessFile::Read(std::uint64_t offset, std::size_t n) const {
    std::string buf(n, '\0');
    std::size_t done = 0;
    while (done < n) {
        const ssize_t r = ::pread(fd_, buf.data() + done, n - done,
                                  static_cast<off_t>(offset + done));
        if (r < 0) {
            if (errno == EINTR) {
                continue;
            }
            throw std::system_error(errno, std::generic_category(), "pread " + path_);
        }
        if (r == 0) {
            throw std::system_error(std::make_error_code(std::errc::io_error),
                                    "short read " + path_);
        }
        done += static_cast<std::size_t>(r);
    }
    return buf;
}

void SyncDirectory(const std::string& path) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        throw std::system_error(errno, std::generic_category(), "open dir " + path);
    }
    const int rc = ::fsync(fd);
    const int saved = errno;
    ::close(fd);
    if (rc != 0) {
        errno = saved;
        throw std::system_error(errno, std::generic_category(), "fsync dir " + path);
    }
}

}  // namespace simplekv

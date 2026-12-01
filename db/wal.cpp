#include "db/wal.h"

#include <cinttypes>
#include <cstdio>
#include <filesystem>
#include <iostream>

#include "util/coding.h"
#include "util/hash.h"

namespace simplekv {
namespace wal {

namespace {

constexpr std::size_t kHeaderSize = 8;  // checksum + payload_len
constexpr std::uint32_t kChecksumSeed = 0x6d6b7677;  // "mkvw"

// Checksum over the payload length and the payload, so a corrupt length is
// caught too. data points at payload_len.
std::uint32_t Checksum(const char* data, std::size_t n) {
    return MurmurHash3_32(data, n, kChecksumSeed);
}

}  // namespace

std::string FileName(const std::string& dir, std::uint64_t number) {
    char name[32];
    std::snprintf(name, sizeof(name), "%06" PRIu64 ".wal", number);
    return (std::filesystem::path(dir) / name).string();
}

Writer::Writer(const std::string& path, bool sync) : file_(path), sync_(sync) {
    if (sync_) {
        // Make the new file's directory entry durable as well.
        SyncDirectory(std::filesystem::path(path).parent_path().string());
    }
}

void Writer::AddRecord(SequenceNumber seq, ValueType type,
                       std::string_view key, std::string_view value) {
    std::string record(kHeaderSize, '\0');
    PutFixed64(&record, PackSequenceAndType(seq, type));
    PutLengthPrefixed(&record, key);
    PutLengthPrefixed(&record, value);

    const auto payload_len = static_cast<std::uint32_t>(record.size() - kHeaderSize);
    EncodeFixed32(record.data() + 4, payload_len);
    EncodeFixed32(record.data(), Checksum(record.data() + 4, record.size() - 4));

    // One write per record: a crash tears at most the last one.
    file_.Append(record);
    if (sync_) {
        file_.Sync();
    }
}

std::size_t Replay(const std::string& path, const std::function<void(const Record&)>& fn) {
    const RandomAccessFile file(path);
    const std::string contents = file.Read(0, static_cast<std::size_t>(file.size()));
    std::string_view input(contents);

    std::size_t count = 0;
    while (input.size() >= kHeaderSize) {
        const std::uint32_t checksum = DecodeFixed32(input.data());
        const std::uint32_t payload_len = DecodeFixed32(input.data() + 4);
        if (input.size() - kHeaderSize < payload_len ||
            Checksum(input.data() + 4, 4 + std::size_t{payload_len}) != checksum) {
            break;
        }
        std::string_view payload = input.substr(kHeaderSize, payload_len);

        Record record{};
        if (payload.size() < 8) {
            break;
        }
        const std::uint64_t footer = DecodeFixed64(payload.data());
        payload.remove_prefix(8);
        record.seq = footer >> 8;
        record.type = static_cast<ValueType>(footer & 0xff);
        if (!GetLengthPrefixed(&payload, &record.key) ||
            !GetLengthPrefixed(&payload, &record.value) || !payload.empty()) {
            break;
        }

        fn(record);
        ++count;
        input.remove_prefix(kHeaderSize + payload_len);
    }
    if (!input.empty()) {
        std::cerr << "simplekv: dropped " << input.size() << " torn or corrupt bytes at the end of "
                  << path << '\n';
    }
    return count;
}

}  // namespace wal
}  // namespace simplekv

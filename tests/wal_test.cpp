#include "db/wal.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "test_util.h"

namespace simplekv {
namespace {

struct OwnedRecord {
    SequenceNumber seq;
    ValueType type;
    std::string key;
    std::string value;

    bool operator==(const OwnedRecord&) const = default;
};

std::vector<OwnedRecord> ReplayAll(const std::string& path) {
    std::vector<OwnedRecord> out;
    const std::size_t n = wal::Replay(path, [&](const wal::Record& r) {
        out.push_back({r.seq, r.type, std::string(r.key), std::string(r.value)});
    });
    EXPECT_EQ(n, out.size());
    return out;
}

const std::vector<OwnedRecord> kRecords = {
    {1, ValueType::kValue, "a", "1"},
    {2, ValueType::kDeletion, "b", ""},
    {3, ValueType::kValue, "c", std::string(300, 'v')},  // multi-byte varint length
    {4, ValueType::kValue, "", ""},
};

void WriteRecords(const std::string& path, const std::vector<OwnedRecord>& records) {
    wal::Writer writer(path, /*sync=*/false);
    for (const auto& r : records) {
        writer.AddRecord(r.seq, r.type, r.key, r.value);
    }
    writer.Close();
}

TEST(WalTest, FileName) {
    EXPECT_EQ(wal::FileName("/db", 7), "/db/000007.wal");
}

TEST(WalTest, ReplayReturnsRecordsInOrder) {
    test::TempDir dir;
    const std::string path = dir.file("000001.wal");
    WriteRecords(path, kRecords);
    EXPECT_EQ(ReplayAll(path), kRecords);
}

TEST(WalTest, EmptyFileReplaysNothing) {
    test::TempDir dir;
    const std::string path = dir.file("000001.wal");
    WriteRecords(path, {});
    EXPECT_TRUE(ReplayAll(path).empty());
}

TEST(WalTest, TornTailIsDropped) {
    test::TempDir dir;
    const std::string path = dir.file("000001.wal");
    WriteRecords(path, kRecords);
    const auto full = std::filesystem::file_size(path);

    // Cut anywhere inside the last record: the earlier ones survive.
    for (std::uintmax_t cut = 1; cut < 16; ++cut) {
        test::TempDir copy_dir;
        const std::string copy = copy_dir.file("000001.wal");
        std::filesystem::copy_file(path, copy);
        std::filesystem::resize_file(copy, full - cut);
        EXPECT_EQ(ReplayAll(copy),
                  std::vector<OwnedRecord>(kRecords.begin(), kRecords.end() - 1))
            << "cut " << cut;
    }
}

TEST(WalTest, CorruptRecordStopsReplay) {
    test::TempDir dir;
    const std::string path = dir.file("000001.wal");
    WriteRecords(path, kRecords);

    // Flip a byte in the second record's payload (first record: 8-byte
    // header + 8-byte footer + "a" + "1" with 1-byte lengths = 20 bytes).
    {
        std::fstream f(path, std::ios::in | std::ios::out | std::ios::binary);
        f.seekp(20 + 8 + 2);
        f.put('X');
    }
    EXPECT_EQ(ReplayAll(path), std::vector<OwnedRecord>(kRecords.begin(), kRecords.begin() + 1));
}

}  // namespace
}  // namespace simplekv

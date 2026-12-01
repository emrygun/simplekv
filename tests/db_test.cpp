#include "simplekv/db.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <map>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "db/db_impl.h"
#include "table/table_builder.h"
#include "simplekv/error.h"
#include "test_util.h"

namespace simplekv {

namespace {

using test::NumKey;
using KVs = std::vector<std::pair<std::string, std::string>>;

class DBTest : public ::testing::Test {
protected:
    // Manual flushing by default so tests control when SSTs appear.
    DBOptions Manual() {
        DBOptions o;
        o.background_flush_and_compaction = false;
        o.table.block_size = 256;
        return o;
    }

    void Reopen(const DBOptions& options) {
        db_.reset();
        db_ = DB::Open(options, dir_.path());
    }

    std::string Get(std::string_view key, SequenceNumber snapshot = kMaxSequenceNumber) {
        std::string v;
        return db_->Get(key, &v, {.snapshot = snapshot}) ? v : "NOT_FOUND";
    }

    KVs Scan(ReadOptions ro = {}, std::optional<std::string> seek = std::nullopt) {
        auto it = db_->NewIterator(ro);
        if (seek) {
            it->Seek(*seek);
        } else {
            it->SeekToFirst();
        }
        return test::Drain(it.get());
    }

    std::size_t NumFilesWithExtension(std::string_view ext) {
        std::size_t n = 0;
        for (const auto& e : std::filesystem::directory_iterator(dir_.path())) {
            n += e.path().extension() == ext ? 1 : 0;
        }
        return n;
    }
    std::size_t NumSstFiles() { return NumFilesWithExtension(".sst"); }
    std::size_t NumWalFiles() { return NumFilesWithExtension(".wal"); }

    // Simulates a crash: snapshots the files of the open DB, closes it (the
    // flush its destructor does is thrown away) and opens the snapshot. The
    // WAL is written with plain write(), so the snapshot holds every write.
    void CrashAndReopen(const DBOptions& options) {
        namespace fs = std::filesystem;
        test::TempDir snapshot;
        fs::copy(dir_.path(), snapshot.path(), fs::copy_options::recursive |
                                                   fs::copy_options::overwrite_existing);
        db_.reset();
        fs::remove_all(dir_.path());
        fs::copy(snapshot.path(), dir_.path(), fs::copy_options::recursive);
        db_ = DB::Open(options, dir_.path());
    }

    // Internal flush/compaction steps; DB::Open always returns a DBImpl.
    DBImpl& impl() { return static_cast<DBImpl&>(*db_); }

    test::TempDir dir_;
    std::unique_ptr<DB> db_;
};

TEST_F(DBTest, PutGetDeleteInMemTable) {
    Reopen(Manual());
    db_->Put("a", "1");
    db_->Put("b", "2");
    EXPECT_EQ(Get("a"), "1");
    db_->Delete("a");
    EXPECT_EQ(Get("a"), "NOT_FOUND");
    EXPECT_EQ(Get("b"), "2");
    EXPECT_EQ(Get("missing"), "NOT_FOUND");
}

TEST_F(DBTest, ForceFreezeAndFlushToSst) {
    Reopen(Manual());
    EXPECT_FALSE(impl().ForceFreezeMemTable());  // empty: nothing to do

    db_->Put("a", "1");
    ASSERT_TRUE(impl().ForceFreezeMemTable());
    EXPECT_EQ(impl().NumImmutableMemTables(), 1u);
    EXPECT_EQ(Get("a"), "1");  // read from the immutable memtable

    ASSERT_TRUE(impl().FlushOldestImmutable());
    EXPECT_EQ(impl().NumImmutableMemTables(), 0u);
    EXPECT_EQ(impl().NumL0Files(), 1u);
    EXPECT_EQ(NumSstFiles(), 1u);
    EXPECT_EQ(Get("a"), "1");  // read from the SST
    EXPECT_FALSE(impl().FlushOldestImmutable());
}

TEST_F(DBTest, NewerDataShadowsOlderAcrossLayers) {
    Reopen(Manual());
    db_->Put("k", "sst1");
    db_->Put("gone", "x");
    db_->Flush();
    db_->Put("k", "sst2");
    db_->Flush();
    db_->Put("k", "mem");
    db_->Delete("gone");
    ASSERT_EQ(impl().NumL0Files(), 2u);

    EXPECT_EQ(Get("k"), "mem");
    EXPECT_EQ(Get("gone"), "NOT_FOUND");  // memtable tombstone hides SST value
    EXPECT_EQ(Scan(), (KVs{{"k", "mem"}}));

    db_->Flush();  // tombstone now lives in an SST too
    EXPECT_EQ(Get("gone"), "NOT_FOUND");
    EXPECT_EQ(Scan(), (KVs{{"k", "mem"}}));
}

TEST_F(DBTest, SnapshotReadsAcrossMemTableAndSsts) {
    Reopen(Manual());
    db_->Put("k", "v1");
    const SequenceNumber s1 = db_->GetSnapshot();
    db_->Flush();
    db_->Put("k", "v2");
    const SequenceNumber s2 = db_->GetSnapshot();
    db_->Delete("k");

    EXPECT_EQ(Get("k", s1), "v1");
    EXPECT_EQ(Get("k", s2), "v2");
    EXPECT_EQ(Get("k"), "NOT_FOUND");

    ReadOptions ro;
    ro.snapshot = s1;
    EXPECT_EQ(Scan(ro), (KVs{{"k", "v1"}}));
}

TEST_F(DBTest, ScanWithBoundsAcrossLayers) {
    Reopen(Manual());
    for (int i = 0; i < 100; ++i) {
        db_->Put(NumKey(i), "v" + std::to_string(i));
        if (i % 30 == 29) {
            db_->Flush();  // spread keys over several SSTs + memtable
        }
    }
    ASSERT_EQ(impl().NumL0Files(), 3u);

    ReadOptions ro;
    ro.upper_bound = NumKey(45);
    const KVs got = Scan(ro, NumKey(40));
    ASSERT_EQ(got.size(), 5u);
    EXPECT_EQ(got.front().first, NumKey(40));
    EXPECT_EQ(got.back().first, NumKey(44));

    // [35, 65) spans SSTs and the memtable; SeekToFirst starts at the lower bound.
    ro.lower_bound = NumKey(35);
    ro.upper_bound = NumKey(65);
    const KVs range = Scan(ro);
    ASSERT_EQ(range.size(), 30u);
    EXPECT_EQ(range.front().first, NumKey(35));
    EXPECT_EQ(range.back().first, NumKey(64));

    // Seek below the lower bound is clamped to it; above it is honored.
    EXPECT_EQ(Scan(ro, NumKey(10)), range);
    EXPECT_EQ(Scan(ro, NumKey(60)).front().first, NumKey(60));

    // Empty and inverted ranges yield nothing.
    ro.lower_bound = ro.upper_bound = NumKey(50);
    EXPECT_TRUE(Scan(ro).empty());
    ro.lower_bound = NumKey(60);
    EXPECT_TRUE(Scan(ro).empty());

    EXPECT_EQ(Scan().size(), 100u);
}

TEST_F(DBTest, SizeLimitFreezesMemTables) {
    DBOptions o = Manual();
    o.memtable.max_size = 1024;
    o.memtable.max_memtables = 100;
    Reopen(o);
    for (int i = 0; i < 200; ++i) {
        db_->Put(NumKey(i), std::string(50, 'x'));
    }
    EXPECT_GT(impl().NumImmutableMemTables(), 5u);
    db_->Flush();
    EXPECT_EQ(impl().NumImmutableMemTables(), 0u);
    for (int i = 0; i < 200; ++i) {
        ASSERT_EQ(Get(NumKey(i)), std::string(50, 'x')) << i;
    }
}

TEST_F(DBTest, ReopenRecoversFlushedDataAndSequence) {
    Reopen(Manual());
    db_->Put("a", "1");
    db_->Flush();
    db_->Put("b", "2");          // only in the memtable
    const SequenceNumber last = db_->GetSnapshot();
    Reopen(Manual());            // destructor flushes the memtable

    EXPECT_EQ(Get("a"), "1");
    EXPECT_EQ(Get("b"), "2");
    EXPECT_EQ(db_->GetSnapshot(), last);
    EXPECT_GT(db_->Put("c", "3"), last);  // sequence continues

    // New files do not clobber old ones.
    db_->Flush();
    EXPECT_EQ(impl().NumL0Files(), 3u);
    Reopen(Manual());
    EXPECT_EQ(Scan(), (KVs{{"a", "1"}, {"b", "2"}, {"c", "3"}}));
}

// ---------------------------------------------------------------- WAL

TEST_F(DBTest, RecoversUnflushedWritesFromWal) {
    Reopen(Manual());
    db_->Put("a", "1");
    db_->Put("b", "2");
    db_->Delete("a");
    db_->Put("c", "3");
    const SequenceNumber last = db_->GetSnapshot();
    EXPECT_EQ(impl().NumL0Files(), 0u);

    CrashAndReopen(Manual());
    EXPECT_EQ(Get("a"), "NOT_FOUND");
    EXPECT_EQ(Get("b"), "2");
    EXPECT_EQ(Get("c"), "3");
    EXPECT_EQ(db_->GetSnapshot(), last);
    EXPECT_GT(db_->Put("d", "4"), last);  // sequence continues
    // Replayed into one L0 table; only the new active memtable has a log.
    EXPECT_EQ(impl().NumL0Files(), 1u);
    EXPECT_EQ(NumWalFiles(), 1u);
}

TEST_F(DBTest, RecoversImmutableAndActiveMemTables) {
    DBOptions o = Manual();
    o.memtable.max_size = 300;
    Reopen(o);
    for (int i = 0; i < 50; ++i) {
        db_->Put(NumKey(i), std::string(50, static_cast<char>('a' + i % 26)));
    }
    ASSERT_GT(impl().NumImmutableMemTables(), 2u);
    ASSERT_TRUE(impl().FlushOldestImmutable());  // some data in an SST, the rest only in logs

    CrashAndReopen(o);
    const KVs scan = Scan();
    ASSERT_EQ(scan.size(), 50u);
    for (int i = 0; i < 50; ++i) {
        EXPECT_EQ(scan[static_cast<std::size_t>(i)].first, NumKey(i));
        EXPECT_EQ(scan[static_cast<std::size_t>(i)].second,
                  std::string(50, static_cast<char>('a' + i % 26)));
    }
    EXPECT_EQ(NumWalFiles(), 1u);
}

TEST_F(DBTest, FlushDeletesTheMemTableLog) {
    Reopen(Manual());
    db_->Put("a", "1");
    EXPECT_TRUE(std::filesystem::exists(dir_.file("000001.wal")));
    db_->Flush();
    EXPECT_FALSE(std::filesystem::exists(dir_.file("000001.wal")));
    EXPECT_TRUE(std::filesystem::exists(dir_.file("000001.sst")));
    EXPECT_TRUE(std::filesystem::exists(dir_.file("000002.wal")));  // new active memtable
}

TEST_F(DBTest, SkipsWalOfAlreadyFlushedMemTable) {
    Reopen(Manual());
    db_->Put("a", "1");
    test::TempDir saved;
    std::filesystem::copy_file(dir_.file("000001.wal"), saved.file("000001.wal"));
    db_->Flush();
    db_->Put("a", "2");
    // As if the crash came after the flush installed 000001.sst but before
    // it deleted the log.
    std::filesystem::copy_file(saved.file("000001.wal"), dir_.file("000001.wal"));

    CrashAndReopen(Manual());
    EXPECT_EQ(Get("a"), "2");
    EXPECT_EQ(impl().NumL0Files(), 2u);  // 000001.sst once, plus the replayed 000002
    EXPECT_EQ(NumWalFiles(), 1u);
}

TEST_F(DBTest, IteratorIgnoresWritesAfterCreation) {
    Reopen(Manual());
    db_->Put("a", "1");
    auto it = db_->NewIterator();
    db_->Put("b", "2");
    db_->Put("a", "changed");
    it->SeekToFirst();
    EXPECT_EQ(test::Drain(it.get()), (KVs{{"a", "1"}}));
}

TEST_F(DBTest, OpenFailsCleanlyOnCorruptTable) {
    {
        WritableFile f(dir_.file("000001.sst"));
        f.Append(std::string(100, 'j'));
        f.Close();
    }
    EXPECT_THROW(DB::Open(Manual(), dir_.path()), CorruptionError);
}

TEST_F(DBTest, OpenRemovesLeftoverTempFiles) {
    {
        WritableFile f(dir_.file("000099.sst.tmp"));
        f.Append("half written");
        f.Close();
    }
    Reopen(Manual());
    EXPECT_FALSE(std::filesystem::exists(dir_.file("000099.sst.tmp")));
    EXPECT_EQ(impl().NumL0Files(), 0u);
}

TEST_F(DBTest, BackgroundFlushWithConcurrentReadersAndWriters) {
    DBOptions o;
    o.memtable.max_size = 4096;
    o.table.block_size = 512;
    Reopen(o);

    constexpr int kWriters = 4;
    constexpr int kPerWriter = 2000;
    std::vector<std::thread> threads;
    for (int t = 0; t < kWriters; ++t) {
        threads.emplace_back([this, t] {
            for (int i = 0; i < kPerWriter; ++i) {
                const int n = t * kPerWriter + i;
                db_->Put(NumKey(n), std::to_string(n));
            }
        });
    }
    std::atomic<bool> done{false};
    std::thread reader([&] {
        // Every key written so far stays readable while flushes run.
        while (!done) {
            std::string v;
            for (int n = 0; n < kWriters * kPerWriter; n += 97) {
                if (db_->Get(NumKey(n), &v)) {
                    ASSERT_EQ(v, std::to_string(n));
                }
            }
        }
    });
    for (auto& th : threads) {
        th.join();
    }
    done = true;
    reader.join();

    // Give the background thread time to drain the immutable list.
    for (int i = 0; i < 500 && impl().NumImmutableMemTables() > 0; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    EXPECT_EQ(impl().NumImmutableMemTables(), 0u);
    EXPECT_GT(NumSstFiles(), 0u);  // in L0, or already compacted further down
    for (int n = 0; n < kWriters * kPerWriter; ++n) {
        ASSERT_EQ(Get(NumKey(n)), std::to_string(n)) << n;
    }
    EXPECT_EQ(Scan().size(), static_cast<std::size_t>(kWriters * kPerWriter));
}

// ---------------------------------------------------------------- compaction

class DBCompactionTest : public DBTest {
protected:
    DBOptions Compacting() {
        DBOptions o = Manual();
        o.compaction.level0_file_num_compaction_trigger = 2;
        o.compaction.max_levels = 3;
        o.compaction.target_file_size = 1024;  // many small output files
        return o;
    }

    void CompactAll() {
        while (impl().MaybeCompact()) {
        }
    }

    std::size_t NumLiveFiles() {
        std::size_t n = 0;
        for (int level = 0; level <= 3; ++level) {
            n += impl().NumFilesAtLevel(level);
        }
        return n;
    }

    // Every key in the model reads back, and a full scan equals the model.
    void ExpectMatches(const std::map<std::string, std::string>& model) {
        for (const auto& [k, v] : model) {
            ASSERT_EQ(Get(k), v) << k;
        }
        EXPECT_EQ(Scan(), KVs(model.begin(), model.end()));
    }
};

TEST_F(DBCompactionTest, L0IsCompactedIntoL1) {
    Reopen(Compacting());
    db_->Put("a", "1");
    db_->Flush();
    db_->Put("a", "2");
    db_->Put("b", "1");
    db_->Flush();
    ASSERT_EQ(impl().NumL0Files(), 2u);

    ASSERT_TRUE(impl().MaybeCompact());
    EXPECT_EQ(impl().NumL0Files(), 0u);
    EXPECT_EQ(impl().NumFilesAtLevel(1), 1u);
    EXPECT_EQ(Scan(), (KVs{{"a", "2"}, {"b", "1"}}));
    EXPECT_EQ(NumSstFiles(), 1u);  // inputs deleted

    // L2 is empty, so L1 is "too big" for it: the next pick is L1 -> L2.
    ASSERT_TRUE(impl().MaybeCompact());
    EXPECT_EQ(impl().NumFilesAtLevel(1), 0u);
    EXPECT_EQ(impl().NumFilesAtLevel(2), 1u);
    EXPECT_EQ(Scan(), (KVs{{"a", "2"}, {"b", "1"}}));
}

TEST_F(DBCompactionTest, TombstonesDroppedAtBottomLevel) {
    Reopen(Compacting());
    db_->Put("a", "1");
    db_->Put("b", "1");
    db_->Flush();
    db_->Delete("a");
    db_->Flush();
    CompactAll();
    EXPECT_EQ(Get("a"), "NOT_FOUND");
    EXPECT_EQ(Scan(), (KVs{{"b", "1"}}));
}

TEST_F(DBCompactionTest, TombstoneKeptWhileOlderValueIsDeeper) {
    Reopen(Compacting());
    // Push "a" = 1 down to L2.
    db_->Put("a", "1");
    db_->Flush();
    db_->Put("z", "1");
    db_->Flush();
    ASSERT_TRUE(impl().MaybeCompact());  // L0 -> L1
    ASSERT_TRUE(impl().MaybeCompact());  // L1 -> L2 (L2 empty: ratio 0)
    ASSERT_EQ(impl().NumFilesAtLevel(2), 1u);

    // Delete it and compact only into L1: the tombstone must survive there,
    // or the old value in L2 would come back.
    db_->Delete("a");
    db_->Flush();
    db_->Put("y", "1");
    db_->Flush();
    ASSERT_TRUE(impl().MaybeCompact());  // L0 -> L1
    EXPECT_EQ(impl().NumFilesAtLevel(2), 1u);
    EXPECT_EQ(Get("a"), "NOT_FOUND");
    EXPECT_EQ(Scan(), (KVs{{"y", "1"}, {"z", "1"}}));
}

TEST_F(DBCompactionTest, RandomWorkloadMatchesModelAcrossReopen) {
    Reopen(Compacting());
    std::map<std::string, std::string> model;
    std::mt19937 rng(1234);

    for (int round = 0; round < 30; ++round) {
        for (int i = 0; i < 100; ++i) {
            const std::string key = NumKey(static_cast<int>(rng() % 500));
            if (rng() % 4 == 0) {
                db_->Delete(key);
                model.erase(key);
            } else {
                const std::string value = "v" + std::to_string(round) + "_" + std::to_string(i);
                db_->Put(key, value);
                model[key] = value;
            }
        }
        db_->Flush();
        CompactAll();
        ExpectMatches(model);
    }
    EXPECT_GT(impl().NumFilesAtLevel(1) + impl().NumFilesAtLevel(2) + impl().NumFilesAtLevel(3), 0u);
    EXPECT_EQ(NumSstFiles(), NumLiveFiles());  // no leftover inputs

    // The manifest brings every file back at its level.
    const std::size_t l0 = impl().NumL0Files();
    const std::size_t l3 = impl().NumFilesAtLevel(3);
    Reopen(Compacting());
    EXPECT_EQ(impl().NumL0Files(), l0);
    EXPECT_EQ(impl().NumFilesAtLevel(3), l3);
    ExpectMatches(model);
}

TEST_F(DBCompactionTest, BoundedScanOverCompactedLevels) {
    Reopen(Compacting());
    std::map<std::string, std::string> model;
    for (int i = 0; i < 300; ++i) {
        db_->Put(NumKey(i), "v" + std::to_string(i));
        model[NumKey(i)] = "v" + std::to_string(i);
        if (i % 50 == 49) {
            db_->Flush();
        }
    }
    CompactAll();
    for (int i = 100; i < 200; i += 2) {  // tombstones inside the range
        db_->Delete(NumKey(i));
        model.erase(NumKey(i));
    }
    db_->Flush();
    ASSERT_GT(NumLiveFiles() - impl().NumL0Files(), 1u);  // several L1+ files

    ReadOptions ro;
    ro.lower_bound = NumKey(90);
    ro.upper_bound = NumKey(210);
    const KVs want(model.lower_bound(NumKey(90)), model.lower_bound(NumKey(210)));
    EXPECT_EQ(Scan(ro), want);
}

TEST_F(DBCompactionTest, OpenDeletesFilesNotInManifest) {
    Reopen(Compacting());
    db_->Put("a", "1");
    db_->Flush();
    db_.reset();
    {
        // Same shape as the output of a compaction that crashed before its
        // manifest update.
        TableBuilder builder(TableOptions{}, dir_.file("000999.sst"));
        builder.Add(test::IKey("a", 999), "stale");
        builder.Finish();
    }
    Reopen(Compacting());
    EXPECT_FALSE(std::filesystem::exists(dir_.file("000999.sst")));
    EXPECT_EQ(Get("a"), "1");
}

TEST_F(DBCompactionTest, IteratorOpenDuringCompactionStillWorks) {
    Reopen(Compacting());
    db_->Put("a", "1");
    db_->Flush();
    db_->Put("b", "1");
    db_->Flush();
    auto it = db_->NewIterator();
    CompactAll();  // deletes the files the iterator reads
    it->SeekToFirst();
    EXPECT_EQ(test::Drain(it.get()), (KVs{{"a", "1"}, {"b", "1"}}));
}

}  // namespace
}  // namespace simplekv

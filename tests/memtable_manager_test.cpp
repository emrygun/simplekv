#include "db/memtable_manager.h"

#include <set>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "db/sequence.h"

namespace simplekv {
namespace memtable {
namespace {

// Logical bytes of one write: key + 8 (seq) + 1 (type) + value.
constexpr std::size_t EntryBytes(std::string_view key, std::string_view value) {
    return key.size() + 9 + value.size();
}

MemTableOptions SmallOptions(std::size_t max_size, std::size_t max_memtables = 2) {
    MemTableOptions o;
    o.max_size = max_size;
    o.max_memtables = max_memtables;
    return o;
}

class MemTableManagerTest : public ::testing::Test {
protected:
    void Init(MemTableOptions options) {
        seq_ = std::make_shared<SequenceGenerator>();
        m_ = std::make_unique<MemTableManager>(options, seq_);
    }

    GetResult Lookup(std::string_view key, SequenceNumber seq = kMaxSequenceNumber) {
        value_.clear();
        return m_->Get(LookupKey(key, seq), &value_);
    }

    std::shared_ptr<SequenceGenerator> seq_;
    std::unique_ptr<MemTableManager> m_;
    std::string value_;
};

TEST_F(MemTableManagerTest, WritesGetConsecutiveSequenceNumbers) {
    Init(MemTableOptions{});
    EXPECT_EQ(m_->Put("a", "1"), 1u);
    EXPECT_EQ(m_->Put("b", "2"), 2u);
    EXPECT_EQ(m_->Delete("a"), 3u);
    EXPECT_EQ(seq_->LastSequence(), 3u);
}

TEST_F(MemTableManagerTest, PutGetDelete) {
    Init(MemTableOptions{});
    m_->Put("a", "1");
    ASSERT_EQ(Lookup("a"), GetResult::kFound);
    EXPECT_EQ(value_, "1");

    m_->Delete("a");
    EXPECT_EQ(Lookup("a"), GetResult::kDeleted);
    EXPECT_EQ(Lookup("missing"), GetResult::kNotFound);
}

TEST_F(MemTableManagerTest, NoSwitchBelowLimit) {
    Init(SmallOptions(1000));
    m_->Put("a", "1");
    m_->Put("b", "2");
    EXPECT_EQ(m_->NumImmutable(), 0u);
}

TEST_F(MemTableManagerTest, SoftLimitSwitchesOnTheNextWrite) {
    // Limit equals one entry: the first write fits, reaching the limit; the
    // switch happens before the *second* write, not after the first.
    Init(SmallOptions(EntryBytes("k1", "v1")));
    m_->Put("k1", "v1");
    EXPECT_EQ(m_->NumImmutable(), 0u);
    m_->Put("k2", "v2");
    EXPECT_EQ(m_->NumImmutable(), 1u);
}

TEST_F(MemTableManagerTest, WriteThatCrossesLimitStaysInOldMemTable) {
    // Limit is below one entry, but the first write still lands in the
    // initial memtable (soft limit: checked before the write).
    Init(SmallOptions(1));
    m_->Put("k1", "a-long-value-over-the-limit");
    EXPECT_EQ(m_->NumImmutable(), 0u);
    m_->Put("k2", "v2");
    EXPECT_EQ(m_->NumImmutable(), 1u);
}

TEST_F(MemTableManagerTest, ValuesInImmutableMemTablesAreReadable) {
    Init(SmallOptions(1, /*max_memtables=*/10));
    m_->Put("k1", "v1");  // ends up in the oldest immutable
    m_->Put("k2", "v2");
    m_->Put("k3", "v3");  // active
    ASSERT_EQ(m_->NumImmutable(), 2u);

    for (const auto& [k, v] : {std::pair{"k1", "v1"}, {"k2", "v2"}, {"k3", "v3"}}) {
        ASSERT_EQ(Lookup(k), GetResult::kFound) << k;
        EXPECT_EQ(value_, v);
    }
}

TEST_F(MemTableManagerTest, NewerImmutableShadowsOlderImmutable) {
    Init(SmallOptions(1, 10));
    m_->Put("a", "old");    // imm #2 (oldest)
    m_->Put("a", "new");    // imm #1
    m_->Put("x", "filler"); // active
    ASSERT_EQ(m_->NumImmutable(), 2u);
    ASSERT_EQ(Lookup("a"), GetResult::kFound);
    EXPECT_EQ(value_, "new");
}

TEST_F(MemTableManagerTest, TombstoneInActiveHidesValueInImmutable) {
    Init(SmallOptions(1, 10));
    const SequenceNumber put_seq = m_->Put("a", "v1");  // goes to an immutable
    m_->Delete("a");                                    // active
    ASSERT_EQ(m_->NumImmutable(), 1u);

    EXPECT_EQ(Lookup("a"), GetResult::kDeleted);
    // The old version is still visible to a snapshot taken before the delete.
    ASSERT_EQ(Lookup("a", put_seq), GetResult::kFound);
    EXPECT_EQ(value_, "v1");
}

TEST_F(MemTableManagerTest, SnapshotReadAcrossMemTables) {
    Init(SmallOptions(1, 10));
    const SequenceNumber s1 = m_->Put("a", "v1");
    const SequenceNumber s2 = m_->Put("a", "v2");
    m_->Put("a", "v3");

    ASSERT_EQ(Lookup("a", s1), GetResult::kFound);
    EXPECT_EQ(value_, "v1");
    ASSERT_EQ(Lookup("a", s2), GetResult::kFound);
    EXPECT_EQ(value_, "v2");
    ASSERT_EQ(Lookup("a"), GetResult::kFound);
    EXPECT_EQ(value_, "v3");
}

// Documents current behavior: with no flush yet, hitting max_memtables does
// not stall (see TODO(stall) in SwitchMemTableLocked). Update this test when
// the stall is implemented.
TEST_F(MemTableManagerTest, ExceedingMaxMemTablesCurrentlyDoesNotStall) {
    Init(SmallOptions(1, /*max_memtables=*/2));
    for (int i = 0; i < 5; ++i) {
        m_->Put("k" + std::to_string(i), "v");
    }
    EXPECT_EQ(m_->NumImmutable(), 4u);
    for (int i = 0; i < 5; ++i) {
        EXPECT_EQ(Lookup("k" + std::to_string(i)), GetResult::kFound);
    }
}

TEST_F(MemTableManagerTest, ConcurrentPutsAreAllReadableWithUniqueSeqs) {
    Init(SmallOptions(4096, 1000));
    constexpr int kThreads = 4;
    constexpr int kPerThread = 5000;

    std::vector<std::vector<SequenceNumber>> seqs(kThreads);
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([this, &seqs, t] {
            for (int i = 0; i < kPerThread; ++i) {
                const int n = t * kPerThread + i;
                seqs[static_cast<std::size_t>(t)].push_back(
                    m_->Put("k" + std::to_string(n), std::to_string(n)));
            }
        });
    }
    for (auto& th : threads) {
        th.join();
    }

    std::set<SequenceNumber> unique;
    for (const auto& v : seqs) {
        unique.insert(v.begin(), v.end());
    }
    EXPECT_EQ(unique.size(), static_cast<std::size_t>(kThreads * kPerThread));
    EXPECT_GT(m_->NumImmutable(), 0u);

    for (int n = 0; n < kThreads * kPerThread; ++n) {
        ASSERT_EQ(Lookup("k" + std::to_string(n)), GetResult::kFound) << n;
        EXPECT_EQ(value_, std::to_string(n));
    }
}

TEST_F(MemTableManagerTest, ForceFreezeSkipsEmptyActive) {
    Init(MemTableOptions{});
    EXPECT_FALSE(m_->ForceFreeze());
    m_->Put("a", "1");
    EXPECT_TRUE(m_->ForceFreeze());
    EXPECT_EQ(m_->NumImmutable(), 1u);
    ASSERT_EQ(Lookup("a"), GetResult::kFound);
    EXPECT_FALSE(m_->ForceFreeze());  // the new active is empty
}

TEST_F(MemTableManagerTest, MemTableIdsIncrease) {
    seq_ = std::make_shared<SequenceGenerator>();
    m_ = std::make_unique<MemTableManager>(MemTableOptions{}, seq_, /*first_memtable_id=*/7);
    m_->Put("a", "1");
    m_->ForceFreeze();
    m_->Put("b", "2");
    m_->ForceFreeze();
    const auto mems = m_->GetMemTables();  // active, then newest -> oldest
    ASSERT_EQ(mems.size(), 3u);
    EXPECT_EQ(mems[0]->id(), 9u);
    EXPECT_EQ(mems[1]->id(), 8u);
    EXPECT_EQ(mems[2]->id(), 7u);
    EXPECT_FALSE(mems[0]->IsFrozen());
    EXPECT_TRUE(mems[1]->IsFrozen());
}

TEST_F(MemTableManagerTest, OldestImmutableAndRemove) {
    Init(MemTableOptions{});
    EXPECT_EQ(m_->OldestImmutable(), nullptr);
    m_->Put("a", "1");
    m_->ForceFreeze();
    m_->Put("b", "2");
    m_->ForceFreeze();

    const auto oldest = m_->OldestImmutable();
    ASSERT_NE(oldest, nullptr);
    EXPECT_EQ(oldest->id(), 1u);
    m_->RemoveImmutable(oldest);
    EXPECT_EQ(m_->NumImmutable(), 1u);
    EXPECT_EQ(Lookup("a"), GetResult::kNotFound);  // gone with its memtable
    EXPECT_EQ(m_->OldestImmutable()->id(), 2u);
}

TEST_F(MemTableManagerTest, LastSequenceTracksWrites) {
    Init(MemTableOptions{});
    EXPECT_EQ(m_->LastSequence(), 0u);
    m_->Put("a", "1");
    m_->Delete("a");
    EXPECT_EQ(m_->LastSequence(), 2u);
}

}  // namespace
}  // namespace memtable
}  // namespace simplekv

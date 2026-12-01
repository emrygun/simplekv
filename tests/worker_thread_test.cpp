#include "db/worker_thread.h"

#include <atomic>
#include <chrono>
#include <stdexcept>
#include <thread>

#include <gtest/gtest.h>

namespace simplekv {
namespace {

// Waits up to ~5s for `count` to reach `n`.
bool WaitFor(const std::atomic<int>& count, int n) {
    for (int i = 0; i < 500 && count.load() < n; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return count.load() >= n;
}

TEST(WorkerThreadTest, ScheduleRunsJob) {
    std::atomic<int> runs{0};
    WorkerThread thread([&] { ++runs; });
    thread.Schedule();
    EXPECT_TRUE(WaitFor(runs, 1));
}

TEST(WorkerThreadTest, DestructorStopsWithoutRunning) {
    std::atomic<int> runs{0};
    { WorkerThread thread([&] { ++runs; }); }
    EXPECT_EQ(runs.load(), 0);
}

TEST(WorkerThreadTest, JobExceptionDoesNotKillThread) {
    std::atomic<int> runs{0};
    WorkerThread thread([&] {
        if (++runs == 1) {
            throw std::runtime_error("disk full");
        }
    });
    thread.Schedule();
    ASSERT_TRUE(WaitFor(runs, 1));
    thread.Schedule();
    EXPECT_TRUE(WaitFor(runs, 2));
}

}  // namespace
}  // namespace simplekv

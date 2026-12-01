#ifndef SIMPLEKV_DB_WORKER_THREAD_H
#define SIMPLEKV_DB_WORKER_THREAD_H

#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

namespace simplekv {

// One worker thread that runs `job` each time Schedule() is called. Schedules
// that arrive while the job is running collapse into one more run. It knows
// nothing about what the job does; DBImpl passes FlushAndCompact.
class WorkerThread {
public:
    explicit WorkerThread(std::function<void()> job);  // starts the thread
    ~WorkerThread();                                   // stops and joins

    WorkerThread(const WorkerThread&) = delete;
    WorkerThread& operator=(const WorkerThread&) = delete;

    void Schedule();

private:
    std::mutex mutex_;
    std::condition_variable cv_;

    bool pending_ = false;
    bool stop_ = false;

    const std::function<void()> job_;

    void Run();

    std::thread thread_;

};
}  // namespace simplekv

#endif  // SIMPLEKV_DB_WORKER_THREAD_H

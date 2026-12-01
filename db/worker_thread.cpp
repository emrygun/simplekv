#include "db/worker_thread.h"

#include <exception>
#include <iostream>
#include <utility>

namespace simplekv {

WorkerThread::WorkerThread(std::function<void()> job) :
    job_(std::move(job)),
    thread_([this] { Run(); }) {}

WorkerThread::~WorkerThread() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
    }
    cv_.notify_one();
    thread_.join();
}

void WorkerThread::Schedule() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        pending_ = true;
    }
    cv_.notify_one();
}

void WorkerThread::Run() {
    std::unique_lock lock(mutex_);
    while (true) {
        cv_.wait(lock, [this] { return stop_ || pending_; });
        if (stop_) {
            return;
        }
        pending_ = false;
        lock.unlock();  // do not block Schedule() while the job runs
        try {
            job_();
        } catch (const std::exception& e) {
            std::cerr << "simplekv: background job failed: " << e.what() << '\n';
        }
        lock.lock();
    }
}

} // namespace simplekv 
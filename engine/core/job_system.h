#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace lethyan {

// Minimal thread pool with a blocking parallel-for. The calling thread takes
// part in the work, so JobSystem(1) runs everything inline with no threads.
class JobSystem {
public:
    // threads = total threads used including the caller; 0 picks the hardware count.
    explicit JobSystem(unsigned threads = 0);
    ~JobSystem();

    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

    // Runs fn(i) for every i in [0, count) and returns when all calls finished.
    void parallelFor(size_t count, const std::function<void(size_t)>& fn);

    unsigned threadCount() const { return static_cast<unsigned>(workers_.size()) + 1; }

private:
    void workerLoop();
    void runBatch();

    std::vector<std::thread> workers_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::condition_variable done_;
    const std::function<void(size_t)>* fn_ = nullptr;
    std::atomic<size_t> next_{0};
    size_t count_ = 0;
    size_t active_ = 0;
    uint64_t generation_ = 0;
    bool stop_ = false;
};

}  // namespace lethyan

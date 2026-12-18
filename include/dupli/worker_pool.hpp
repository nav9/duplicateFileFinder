#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <exception>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace dupli {

/// Hardware worker count with a modest cap so very large machines do not open
/// hundreds of threads for one scan.
inline size_t default_worker_count() {
    const unsigned int hardware = std::thread::hardware_concurrency();
    size_t count = hardware == 0 ? 2 : static_cast<size_t>(hardware);
    count = std::min<size_t>(count, 16);
    return std::max<size_t>(count, 1);
}

/// Small reusable worker-pool driver. Each run() call distributes indices over
/// the calling thread and up to worker_count-1 helper threads. The first
/// exception thrown by a task is rethrown to the caller after all workers join.
class WorkerPool {
public:
    explicit WorkerPool(size_t worker_count = default_worker_count())
        : m_workers(std::max<size_t>(1, worker_count)) {}

    size_t size() const { return m_workers; }

    template <typename Fn>
    void run(size_t count, Fn&& fn) {
        if (count == 0) return;
        const size_t workers = std::min(m_workers, count);
        if (workers <= 1) {
            for (size_t i = 0; i < count; ++i) fn(i);
            return;
        }

        std::atomic<size_t> next{0};
        std::mutex error_mutex;
        std::exception_ptr error;
        auto worker = [&]() {
            for (;;) {
                const size_t index = next.fetch_add(1, std::memory_order_relaxed);
                if (index >= count) return;
                try {
                    fn(index);
                } catch (...) {
                    std::lock_guard<std::mutex> lock(error_mutex);
                    if (!error) error = std::current_exception();
                    next.store(count, std::memory_order_relaxed);
                    return;
                }
            }
        };

        std::vector<std::thread> threads;
        threads.reserve(workers - 1);
        for (size_t i = 1; i < workers; ++i) {
            try {
                threads.emplace_back(worker);
            } catch (...) {
                // If a thread cannot be started, the existing workers (including
                // the calling thread below) still finish the whole range.
                break;
            }
        }
        worker();
        for (auto& thread : threads) {
            if (thread.joinable()) thread.join();
        }
        if (error) std::rethrow_exception(error);
    }

private:
    size_t m_workers;
};

template <typename Fn>
void parallel_for(size_t count, size_t worker_count, Fn&& fn) {
    WorkerPool pool(worker_count);
    pool.run(count, std::forward<Fn>(fn));
}

} // namespace dupli

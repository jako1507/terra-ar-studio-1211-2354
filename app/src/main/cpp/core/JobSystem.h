// TERRA AR Studio — barcha apparat yadrolarini ishga soluvchi thread-pool.
#pragma once
#include <cstdint>
#include <cstddef>
#include <functional>
#include <future>
#include <vector>
#include <queue>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>

namespace terra {

class JobSystem {
public:
    explicit JobSystem(unsigned threads = 0);
    ~JobSystem();
    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

    unsigned workerCount() const { return unsigned(workers_.size()) + 1; }

    template <class F>
    auto submit(F&& f) -> std::future<decltype(f())> {
        using R = decltype(f());
        auto task = std::make_shared<std::packaged_task<R()>>(std::forward<F>(f));
        std::future<R> fut = task->get_future();
        {
            std::lock_guard<std::mutex> lk(mu_);
            queue_.emplace([task]() { (*task)(); });
        }
        cv_.notify_one();
        return fut;
    }

    // [0, n) ni grain bo'laklarga bo'lib parallel bajaradi; chaqiruvchi thread ham ishlaydi.
    void parallelFor(size_t n, size_t grain, const std::function<void(size_t, size_t)>& fn);

private:
    void workerLoop();
    std::vector<std::thread> workers_;
    std::queue<std::function<void()>> queue_;
    std::mutex mu_;
    std::condition_variable cv_;
    std::atomic<bool> stop_{false};
};

} // namespace terra

#include "core/JobSystem.h"
#include "math/TerraMath.h"

namespace terra {

JobSystem::JobSystem(unsigned threads) {
    unsigned hw = std::thread::hardware_concurrency();
    if (hw == 0) hw = 4;
    unsigned n = threads ? threads : (hw > 1 ? hw - 1 : 1);
    workers_.reserve(n);
    for (unsigned i = 0; i < n; ++i)
        workers_.emplace_back([this] { workerLoop(); });
    TLOGI("JobSystem: %u worker + 1 caller (hardware_concurrency=%u)", n, hw);
}

JobSystem::~JobSystem() {
    stop_.store(true);
    cv_.notify_all();
    for (auto& t : workers_) if (t.joinable()) t.join();
}

void JobSystem::workerLoop() {
    for (;;) {
        std::function<void()> job;
        {
            std::unique_lock<std::mutex> lk(mu_);
            cv_.wait(lk, [this] { return stop_.load() || !queue_.empty(); });
            if (stop_.load() && queue_.empty()) return;
            job = std::move(queue_.front());
            queue_.pop();
        }
        try { job(); }
        catch (const std::exception& e) { TLOGE("Job xato: %s", e.what()); }
        catch (...) { TLOGE("Job noma'lum xato"); }
    }
}

void JobSystem::parallelFor(size_t n, size_t grain, const std::function<void(size_t, size_t)>& fn) {
    if (n == 0) return;
    if (grain == 0) grain = 1;
    size_t chunks = (n + grain - 1) / grain;
    size_t maxChunks = size_t(workerCount()) * 4;
    if (chunks > maxChunks) {
        grain = (n + maxChunks - 1) / maxChunks;
        chunks = (n + grain - 1) / grain;
    }
    if (chunks <= 1) { fn(0, n); return; }
    std::vector<std::future<void>> futs;
    futs.reserve(chunks - 1);
    for (size_t c = 1; c < chunks; ++c) {
        size_t b = c * grain, e = std::min(n, b + grain);
        futs.push_back(submit([&fn, b, e] { fn(b, e); }));
    }
    fn(0, std::min(n, grain));
    for (auto& f : futs) f.wait();
}

} // namespace terra

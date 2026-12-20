#pragma once
/*
 * armistice_parallel.h — std::thread-based parallel_for, no OpenMP DLL.
 *
 * Drop-in replacement for "#pragma omp parallel for" in the distributed C++
 * fleet. Using /openmp:llvm on MSVC links libomp140.x86_64.dll at runtime; that
 * DLL is not present on a naked Windows install, which breaks the onefile
 * distribution. These helpers use only the C++
 * standard library so the exe keeps working on any Windows PC.
 *
 * Use parallel_for for "schedule(static)" cases (each iteration roughly equal
 * cost). Use parallel_for_dynamic for uneven workloads (Mandelbrot escape-time,
 * Lyapunov sweeps where some parameters converge faster).
 */

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <thread>
#include <condition_variable>
#include <exception>
#include <functional>
#include <list>
#include <mutex>
#include <utility>
#include <vector>

namespace armistice {

/* Worker count. Queried once, cached. Respects OMP_NUM_THREADS for parity with
 * the /openmp:llvm behavior it replaces. Clamped to [1, 32]. */
inline unsigned parallel_thread_count() {
    static const unsigned n = []{
        unsigned hw = std::thread::hardware_concurrency();
        if (hw == 0) hw = 4;
#ifdef _MSC_VER
        /* _dupenv_s avoids MSVC's C4996 "getenv is unsafe" warning. */
        char* env = nullptr;
        size_t envLen = 0;
        if (_dupenv_s(&env, &envLen, "OMP_NUM_THREADS") == 0 && env) {
            int v = std::atoi(env);
            if (v > 0) hw = static_cast<unsigned>(v);
            std::free(env);
        }
#else
        if (const char* env = std::getenv("OMP_NUM_THREADS")) {
            int v = std::atoi(env);
            if (v > 0) hw = static_cast<unsigned>(v);
        }
#endif
        if (hw > 32) hw = 32;
        return hw;
    }();
    return n;
}

namespace parallel_detail {

inline thread_local bool insideLoop = false;

class Pool {
    std::mutex mutex;
    std::condition_variable wake;
    std::list<std::function<void()>> queue;
    std::vector<std::thread> workers;
    bool stopping = false;
    void serve() {
        for (;;) {
            std::function<void()> task;
            {
                std::unique_lock<std::mutex> lock(mutex);
                wake.wait(lock, [&] { return stopping || !queue.empty(); });
                if (queue.empty()) return;
                task = std::move(queue.front());
                queue.pop_front();
            }
            task();
        }
    }
public:
    Pool() {
        const unsigned count = parallel_thread_count() - 1;
        workers.reserve(count);
        for (unsigned i = 0; i < count; ++i) {
            try { workers.emplace_back([this] { serve(); }); }
            catch (const std::system_error &) { break; }
        }
    }
    ~Pool() {
        { std::lock_guard<std::mutex> lock(mutex); stopping = true; }
        wake.notify_all();
        for (auto &worker : workers) worker.join();
    }
    unsigned available() const { return static_cast<unsigned>(workers.size()) + 1; }
    void submit(std::list<std::function<void()>> &tasks) {
        // Build the entire group first. An allocation failure cannot leave
        // enqueued references to a caller that has already unwound.
        { std::lock_guard<std::mutex> lock(mutex); queue.splice(queue.end(), tasks); }
        wake.notify_all();
    }
};

inline Pool &pool() {
    static Pool shared;
    return shared;
}

template<typename Work>
void run(int count, Work work) {
    const int lanes = std::min(count, static_cast<int>(pool().available()));
    std::mutex mutex;
    std::condition_variable done;
    int remaining = lanes;
    std::exception_ptr failure;
    auto invoke = [&](int lane) {
        insideLoop = true;
        std::exception_ptr error;
        try { work(lane, lanes); }
        catch (...) { error = std::current_exception(); }
        insideLoop = false;
        std::lock_guard<std::mutex> lock(mutex);
        if (error && !failure) failure = error;
        if (--remaining == 0) done.notify_one();
    };
    std::list<std::function<void()>> tasks;
    for (int lane = 1; lane < lanes; ++lane)
        tasks.emplace_back([&, lane] { invoke(lane); });
    if (!tasks.empty()) pool().submit(tasks);
    invoke(0);
    std::unique_lock<std::mutex> lock(mutex);
    done.wait(lock, [&] { return remaining == 0; });
    if (failure) std::rethrow_exception(failure);
}
} // namespace parallel_detail

// Loop bodies must be independent. Nested calls run inline so no worker
// ever waits for another task on its own pool.
template <typename Body>
void parallel_for(int begin, int end, Body&& body) {
    if (end <= begin) return;
    const long long count = static_cast<long long>(end) - begin;
    if (parallel_detail::insideLoop || count == 1 || parallel_thread_count() == 1) {
        for (int i = begin; i < end; ++i) body(i);
        return;
    }
    parallel_detail::run(static_cast<int>(std::min<long long>(count, parallel_thread_count())),
                         [&](int lane, int lanes) {
        const int lo = static_cast<int>(begin + count * lane / lanes);
        const int hi = static_cast<int>(begin + count * (lane + 1) / lanes);
        for (int i = lo; i < hi; ++i) body(i);
    });
}

template <typename Body>
void parallel_for_dynamic(int begin, int end, Body&& body, int grain = 1) {
    if (end <= begin) return;
    grain = std::max(grain, 1);
    const long long count = static_cast<long long>(end) - begin;
    if (parallel_detail::insideLoop || count <= grain || parallel_thread_count() == 1) {
        for (int i = begin; i < end; ++i) body(i);
        return;
    }
    std::atomic<long long> cursor{begin};
    const long long chunks = (count + grain - 1) / grain;
    parallel_detail::run(static_cast<int>(std::min<long long>(chunks, parallel_thread_count())),
                         [&](int, int) {
        for (;;) {
            const auto lo = cursor.fetch_add(grain, std::memory_order_relaxed);
            if (lo >= end) return;
            const auto hi = std::min<long long>(lo + grain, end);
            for (int i = static_cast<int>(lo); i < hi; ++i) body(i);
        }
    });
}

} // namespace armistice

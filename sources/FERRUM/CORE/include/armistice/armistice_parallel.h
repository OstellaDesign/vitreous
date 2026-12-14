#pragma once
/*
 * armistice_parallel.h — std::thread-based parallel_for, no OpenMP DLL.
 *
 * Drop-in replacement for "#pragma omp parallel for" in the distributed C++
 * fleet. Using /openmp:llvm on MSVC links libomp140.x86_64.dll at runtime; that
 * DLL is not present on a naked Windows install, which breaks the onefile
 * distribution. These helpers use only <thread>/<atomic>/<vector> from the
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

/* parallel_for(begin, end, body) — calls body(i) for each i in [begin, end).
 * Equivalent to "#pragma omp parallel for schedule(static)". Iterations must
 * be independent (no shared writes). */
template <typename Body>
void parallel_for(int begin, int end, Body&& body) {
    const int count = end - begin;
    if (count <= 0) return;

    const unsigned nthreads = std::min<unsigned>(
        parallel_thread_count(), static_cast<unsigned>(count));

    if (nthreads <= 1) {
        for (int i = begin; i < end; ++i) body(i);
        return;
    }

    std::vector<std::thread> pool;
    pool.reserve(nthreads);
    const int chunk = (count + static_cast<int>(nthreads) - 1)
                    / static_cast<int>(nthreads);
    for (unsigned t = 0; t < nthreads; ++t) {
        const int lo = begin + static_cast<int>(t) * chunk;
        const int hi = std::min(lo + chunk, end);
        if (lo >= hi) break;
        pool.emplace_back([lo, hi, &body]{
            for (int i = lo; i < hi; ++i) body(i);
        });
    }
    for (auto& th : pool) th.join();
}

/* parallel_for_dynamic(begin, end, body, grain) — work-stealing loop.
 * Equivalent to "#pragma omp parallel for schedule(dynamic, grain)". Iterations
 * are claimed in chunks of `grain` from a shared atomic cursor, so uneven
 * iteration costs balance across threads. */
template <typename Body>
void parallel_for_dynamic(int begin, int end, Body&& body, int grain = 1) {
    const int count = end - begin;
    if (count <= 0) return;
    if (grain < 1) grain = 1;

    const unsigned nthreads = std::min<unsigned>(
        parallel_thread_count(), static_cast<unsigned>(count));

    if (nthreads <= 1) {
        for (int i = begin; i < end; ++i) body(i);
        return;
    }

    std::atomic<int> cursor{begin};
    std::vector<std::thread> pool;
    pool.reserve(nthreads);
    for (unsigned t = 0; t < nthreads; ++t) {
        pool.emplace_back([&cursor, end, grain, &body]{
            for (;;) {
                const int lo = cursor.fetch_add(grain, std::memory_order_relaxed);
                if (lo >= end) return;
                const int hi = std::min(lo + grain, end);
                for (int i = lo; i < hi; ++i) body(i);
            }
        });
    }
    for (auto& th : pool) th.join();
}

} /* namespace armistice */

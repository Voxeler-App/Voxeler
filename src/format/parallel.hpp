#pragma once

#include <algorithm>
#include <atomic>
#include <exception>
#include <thread>
#include <vector>

namespace vxl {

// Calls f(i) for 0 <= i < count on all cores. f must only write data owned by i. The first exception is passed on once all threads have ended.
template <typename F>
void parallel_for(int count, const F& f) {
    const int workers = std::min(count, std::max(1, static_cast<int>(std::thread::hardware_concurrency())));
    std::atomic<int> next{0};
    std::atomic_flag failed;
    std::exception_ptr problem;
    const auto work = [&] {
        try {
            for (int i = next++; i < count; i = next++) f(i);
        } catch (...) {
            next = count;
            if (!failed.test_and_set()) problem = std::current_exception();
        }
    };
    std::vector<std::thread> threads;
    try {
        for (int i = 1; i < workers; ++i) threads.emplace_back(work);
    } catch (const std::exception&) {
        // Those that did start do the work of the others too.
    }
    work();
    for (std::thread& t : threads) t.join();
    if (problem) std::rethrow_exception(problem);
}

}  // namespace vxl

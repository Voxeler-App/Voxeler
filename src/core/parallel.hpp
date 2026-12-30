#pragma once

#include <algorithm>
#include <atomic>
#include <thread>
#include <vector>

namespace vxl {

// Calls f(i) for 0 <= i < count on all cores. f must not throw and must only write data owned by i.
template <typename F>
void parallel_for(int count, const F& f) {
    const int workers = std::min(count, std::max(1, static_cast<int>(std::thread::hardware_concurrency())));
    std::atomic<int> next{0};
    const auto work = [&] {
        for (int i = next++; i < count; i = next++) f(i);
    };
    std::vector<std::thread> threads;
    for (int i = 1; i < workers; ++i) threads.emplace_back(work);
    work();
    for (std::thread& t : threads) t.join();
}

}  // namespace vxl

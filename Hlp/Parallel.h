#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <stop_token>
#include <thread>
#include <vector>

/// Calls work(i) for each i below count, on as many threads as the processor has, and waits for them.
/// After a stop request no further call is started. The work must not throw.
template <typename Work>
void ParallelFor(size_t count, const std::stop_token& stop, const Work& work)
{
    std::atomic<size_t> next = 0;
    const auto run = [&] {
        for (size_t i = next++; i < count && !stop.stop_requested(); i = next++) {
            work(i);
        }
    };
    std::vector<std::jthread> threads; // joined at the end of the function
    for (size_t i = 1; i < std::min<size_t>(count, std::max(1u, std::thread::hardware_concurrency())); ++i) {
        threads.emplace_back(run);
    }
    run();
}

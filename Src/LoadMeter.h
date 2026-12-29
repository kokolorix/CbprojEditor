#pragma once

#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

/// Measures in the background how busy the computer is.
class LoadMeter {
public:
    struct Sample {
        double time = 0;            ///< Seconds since Start().
        double cpu  = 0;            ///< In percent, over all processors.
        std::optional<double> disk; ///< Likewise over all disks; nothing if Windows does not count that.
    };

    LoadMeter() = default;
    LoadMeter(const LoadMeter&) = delete;
    LoadMeter& operator=(const LoadMeter&) = delete;

    void Start();
    void Stop();
    /// Those since the last call or since Start().
    std::vector<Sample> Take();

private:
    void Measure(const std::stop_token& stop);

    std::mutex mutex_;
    std::condition_variable_any wake_;
    std::vector<Sample> samples_;
    std::jthread thread_; ///< The last one, as it uses the others.
};

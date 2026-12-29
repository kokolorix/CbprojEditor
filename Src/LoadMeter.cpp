#include "LoadMeter.h"

#include <windows.h>
#include <pdh.h>

#include <algorithm>
#include <chrono>
#include <utility>

#pragma comment(lib, "pdh.lib")

namespace {

constexpr std::chrono::milliseconds kInterval(500);

uint64_t Ticks(const FILETIME& time)
{
    return static_cast<uint64_t>(time.dwHighDateTime) << 32 | time.dwLowDateTime;
}

class Processors {
public:
    Processors() { Percent(); }

    /// Since the last call.
    double Percent()
    {
        FILETIME idle{};
        FILETIME kernel{}; // with the idle time
        FILETIME user{};
        GetSystemTimes(&idle, &kernel, &user);
        const uint64_t idleBefore = std::exchange(idle_, Ticks(idle));
        const uint64_t allBefore  = std::exchange(all_, Ticks(kernel) + Ticks(user));
        if (all_ <= allBefore) {
            return 0;
        }
        const double free = static_cast<double>(idle_ - idleBefore) / static_cast<double>(all_ - allBefore);
        return std::clamp(100 * (1 - free), 0.0, 100.0);
    }

private:
    uint64_t idle_ = 0;
    uint64_t all_  = 0;
};

class Disks {
public:
    Disks()
    {
        if (PdhOpenQueryW(nullptr, 0, &query_) != ERROR_SUCCESS) {
            query_ = nullptr;
        } else if (PdhAddEnglishCounterW(query_, L"\\PhysicalDisk(_Total)\\% Idle Time", 0, &idle_) != ERROR_SUCCESS) {
            idle_ = nullptr;
        } else {
            PdhCollectQueryData(query_);
        }
    }
    ~Disks()
    {
        if (query_) {
            PdhCloseQuery(query_);
        }
    }
    Disks(const Disks&) = delete;
    Disks& operator=(const Disks&) = delete;

    /// Since the last call.
    std::optional<double> Percent()
    {
        PDH_FMT_COUNTERVALUE value{};
        if (!idle_ || PdhCollectQueryData(query_) != ERROR_SUCCESS ||
            PdhGetFormattedCounterValue(idle_, PDH_FMT_DOUBLE, nullptr, &value) != ERROR_SUCCESS) {
            return std::nullopt;
        }
        return std::clamp(100 - value.doubleValue, 0.0, 100.0);
    }

private:
    PDH_HQUERY query_  = nullptr;
    PDH_HCOUNTER idle_ = nullptr;
};

} // namespace

void LoadMeter::Start()
{
    Stop();
    samples_.clear();
    thread_ = std::jthread([this](const std::stop_token& stop) { Measure(stop); });
}

void LoadMeter::Stop()
{
    if (thread_.joinable()) {
        thread_.request_stop();
        thread_.join();
    }
}

std::vector<LoadMeter::Sample> LoadMeter::Take()
{
    const std::lock_guard lock(mutex_);
    return std::exchange(samples_, {});
}

void LoadMeter::Measure(const std::stop_token& stop)
{
    const auto start = std::chrono::steady_clock::now();
    Processors processors;
    Disks disks; // the first time this can take a while, which is why all is done here
    std::unique_lock lock(mutex_);
    while (!wake_.wait_for(lock, stop, kInterval, [&stop] { return stop.stop_requested(); })) {
        lock.unlock();
        Sample sample;
        sample.cpu  = processors.Percent();
        sample.disk = disks.Percent();
        sample.time = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        lock.lock();
        samples_.push_back(sample);
    }
}

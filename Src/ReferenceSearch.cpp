#include "ReferenceSearch.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <utility>

#include "TextFile.h"

namespace {

constexpr unsigned kMaxThreads = 8;

} // namespace

void ReferenceSearch::Start(Job job, HWND window, UINT message)
{
    Cancel();
    job_    = std::move(job);
    thread_ = std::jthread([this, window, message, run = run_](std::stop_token stop) {
        Search(stop);
        PostMessageW(window, message, run, 0);
    });
}

void ReferenceSearch::Search(const std::stop_token& stop)
{
    std::atomic<size_t> next = 0;
    const auto work = [&] {
        for (size_t i = next++; i < job_.files.size() && !stop.stop_requested(); i = next++) {
            File& file = job_.files[i];
            try {
                const auto changed = job_.texts.find(symbols::KeyOf(file.path));
                const TextFile read = changed == job_.texts.end() ? ReadTextFile(file.path) : TextFile{};
                file.references = symbols::ReferencesIn(*job_.snapshot, job_.unsaved, job_.subject, file.path,
                                                        changed == job_.texts.end() ? read.text : changed->second);
            } catch (const std::exception&) { // such as no memory; the file counts as one without references
            }
        }
    };
    std::vector<std::jthread> threads;
    for (unsigned i = 1; i < std::clamp(std::thread::hardware_concurrency(), 1u, kMaxThreads); ++i) {
        threads.emplace_back(work);
    }
    work();
}

void ReferenceSearch::Cancel()
{
    if (Running()) {
        thread_.request_stop();
        thread_.join();
    }
    job_ = {};
    ++run_;
}

bool ReferenceSearch::Take(WPARAM run, std::vector<File>& files)
{
    if (run != run_ || !Running()) {
        return false;
    }
    thread_.join();
    files = std::move(job_.files);
    std::erase_if(files, [](const File& file) { return file.references.empty(); });
    job_ = {};
    return true;
}

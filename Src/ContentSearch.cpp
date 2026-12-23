#include "ContentSearch.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <mutex>
#include <string_view>
#include <utility>

#include "NamePattern.h"
#include "TextFile.h"

namespace {

constexpr unsigned kMaxThreads = 4; // they mostly wait for the disk

/// The first occurrence of the text, which is in lower case. Returns false if there is none.
bool FindFirst(const std::wstring& path, const std::wstring& text, TextPosition& position)
{
    const TextFile file = ReadTextFile(path);
    if (!file.error.empty()) {
        return false;
    }
    const std::wstring content = ToLower(FromUtf8(file.text));
    const size_t found = content.find(text);
    if (found == std::wstring::npos) {
        return false;
    }
    size_t start = 0;
    for (size_t i = content.find_first_of(L"\r\n"); i < found; i = content.find_first_of(L"\r\n", start)) {
        start = i + (content[i] == L'\r' && content[i + 1] == L'\n' ? 2 : 1);
        ++position.line;
    }
    position.column = found - start;
    position.length = text.size();
    return true;
}

} // namespace

void ContentSearch::Start(std::vector<std::wstring> files, const std::wstring& text, HWND window, UINT message)
{
    Cancel();
    files_ = std::move(files);
    thread_ = std::jthread([this, window, message, text = ToLower(text), run = run_](std::stop_token stop) {
        Search(text, stop);
        PostMessageW(window, message, run, 0);
    });
}

void ContentSearch::Search(const std::wstring& text, const std::stop_token& stop)
{
    std::atomic<size_t> next = 0;
    std::mutex mutex;
    const auto work = [&] {
        for (size_t i = next++; i < files_.size() && !stop.stop_requested(); i = next++) {
            try {
                if (TextPosition position; FindFirst(files_[i], text, position)) {
                    const std::lock_guard lock(mutex);
                    hits_.emplace(files_[i], position);
                }
            } catch (const std::exception&) { // such as no memory; the file counts as one without the text
            }
        }
    };
    std::vector<std::jthread> threads;
    for (unsigned i = 1; i < std::clamp(std::thread::hardware_concurrency(), 1u, kMaxThreads); ++i) {
        threads.emplace_back(work);
    }
    work();
}

void ContentSearch::Cancel()
{
    if (Running()) {
        thread_.request_stop();
        thread_.join();
    }
    hits_.clear();
    ++run_;
}

bool ContentSearch::Take(WPARAM run, ContentHits& hits)
{
    if (run != run_ || !Running()) {
        return false;
    }
    thread_.join();
    hits = std::move(hits_);
    hits_.clear();
    return true;
}

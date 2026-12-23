#include "Loader.h"

#include <exception>

#include "Xml.h"

namespace {

std::unique_ptr<LoadResult> Read(const std::filesystem::path& file, LoadProgress& progress, std::stop_token stop)
{
    auto result = std::make_unique<LoadResult>();
    result->file = file;
    try {
        if (EqualNoCase(file.extension().wstring(), L".groupproj")) {
            result->content = LoadProjectGroup(file, &progress, stop);
        } else {
            result->content = LoadProject(file);
        }
    } catch (const xml::Error& error) {
        result->error = error.Message();
    } catch (const std::exception&) { // such as no memory; it must not end the process
        result->error = L"The file could not be read.";
    }
    return result;
}

} // namespace

void Loader::Start(const std::filesystem::path& file, HWND window, UINT message)
{
    Cancel();
    file_ = file;
    progress_.done = 0;
    progress_.total = 0;
    thread_ = std::jthread([this, file, window, message, run = run_](std::stop_token stop) {
        result_ = Read(file, progress_, stop);
        PostMessageW(window, message, run, 0);
    });
}

void Loader::Cancel()
{
    if (Running()) {
        thread_.request_stop();
        thread_.join();
    }
    result_.reset();
    ++run_;
}

std::unique_ptr<LoadResult> Loader::Take(WPARAM run)
{
    if (run != run_ || !Running()) {
        return nullptr;
    }
    thread_.join();
    return std::move(result_);
}

#include "Loader.h"

#include <chrono>
#include <exception>
#include <utility>

#include "Xml.h"

namespace {

std::unique_ptr<LoadResult> Read(const LoadRequest& request, LoadProgress& progress, std::stop_token stop)
{
    auto result = std::make_unique<LoadResult>();
    result->request = request;
    try {
        const auto start = std::chrono::steady_clock::now();
        ProjectGroup& group = result->group;
        if (request.temporary) {
            group = LoadTemporaryGroup(request.files, &progress, stop);
        } else if (const std::filesystem::path& file = request.files.front();
                   EqualNoCase(file.extension().native(), L".groupproj")) {
            group = LoadProjectGroup(file, &progress, stop);
        } else {
            group.kind = ProjectGroup::Kind::Single;
            group.projects.push_back(LoadProject(file));
            group.active = 0;
        }
        group.loadTime = std::chrono::steady_clock::now() - start;
        DescribeGroup(group);
    } catch (const xml::Error& error) {
        result->error = error.Message();
    } catch (const std::exception&) { // such as no memory; it must not end the process
        result->error = L"The files could not be read.";
    }
    return result;
}

} // namespace

void Loader::Start(LoadRequest request, HWND window, UINT message)
{
    Cancel();
    request_ = std::move(request);
    progress_.done = 0;
    progress_.total = 0;
    thread_ = std::jthread([this, window, message, run = run_](std::stop_token stop) {
        result_ = Read(request_, progress_, stop);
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

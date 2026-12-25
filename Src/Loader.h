#pragma once

#include <windows.h>

#include <atomic>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "Places.h"
#include "Project.h"

struct LoadRequest {
    std::vector<std::filesystem::path> files;
    bool temporary = false; ///< Put the projects into a temporary group; without it there is one file.
    bool add = false;       ///< Add them to what is open instead of replacing it.
    bool reload = false;    ///< They are open already, so the list of recent files stays as it is.
    std::optional<Place> place = std::nullopt; ///< Where to go when they are there.
};

struct LoadResult {
    LoadRequest request;
    ProjectGroup group;
    std::wstring error; ///< Why the file could not be read; empty if it was.
};

/// Reads .cbproj and .groupproj files on a thread of its own, so that the window stays responsive.
class Loader {
public:
    ~Loader() { Cancel(); }

    /// Starts reading, instead of what is still being read. When done, the window gets the message;
    /// Take() then returns the result.
    void Start(LoadRequest request, HWND window, UINT message);
    /// Stops after the project being read. Its message may still arrive, but Take() returns nullptr.
    void Cancel();
    bool Running() const { return thread_.joinable(); }

    /// The result, or nullptr if the message belongs to a canceled run.
    std::unique_ptr<LoadResult> Take(WPARAM run);

    /// The last one started.
    const LoadRequest& Request() const { return request_; }
    const LoadProgress& Progress() const { return progress_; }

private:
    LoadRequest request_;
    LoadProgress progress_;
    std::unique_ptr<LoadResult> result_; ///< Written by the thread, read after joining it.
    WPARAM run_ = 0;                     ///< Tells the messages of successive runs apart.
    std::jthread thread_;
};

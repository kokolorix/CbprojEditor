#pragma once

#include <windows.h>

#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <variant>

#include "Project.h"

struct LoadResult {
    std::filesystem::path file;
    std::variant<Project, ProjectGroup> content;
    std::wstring error; ///< Why the file could not be read; empty if it was.
};

/// Reads a .cbproj or .groupproj on a thread of its own, so that the window stays responsive.
class Loader {
public:
    ~Loader() { Cancel(); }

    /// Starts reading, instead of a file still being read. When done, the window gets the message;
    /// Take() then returns the result.
    void Start(const std::filesystem::path& file, HWND window, UINT message);
    /// Stops after the project being read. Its message may still arrive, but Take() returns nullptr.
    void Cancel();
    bool Running() const { return thread_.joinable(); }

    /// The result, or nullptr if the message belongs to a canceled run.
    std::unique_ptr<LoadResult> Take(WPARAM run);

    const std::filesystem::path& File() const { return file_; }
    const LoadProgress& Progress() const { return progress_; }

private:
    std::filesystem::path file_;
    LoadProgress progress_;
    std::unique_ptr<LoadResult> result_; ///< Written by the thread, read after joining it.
    WPARAM run_ = 0;                     ///< Tells the messages of successive runs apart.
    std::jthread thread_;
};

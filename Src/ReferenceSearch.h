#pragma once

#include <windows.h>

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "SymbolSearch.h"

/// Finds the references to a symbol in files, on threads of its own.
class ReferenceSearch {
public:
    struct File {
        std::filesystem::path path;
        std::wstring project; ///< Its name; empty for a file of none.
        std::vector<symbols::Reference> references;
    };
    /// What the search is about. The threads read it, so it holds everything itself.
    struct Job {
        std::shared_ptr<const symbols::Snapshot> snapshot;
        symbols::Unsaved unsaved;
        std::unordered_map<std::wstring, std::string> texts; ///< Of the changed files, by symbols::KeyOf().
        symbols::Subject subject;
        std::vector<File> files; ///< Still without references.
    };

    ~ReferenceSearch() { Cancel(); }

    /// Starts searching, instead of a search that is still running. When done, the window gets the message; Take() then
    /// returns the result.
    void Start(Job job, HWND window, UINT message);
    /// Stops after the files being read. The message may still arrive, but Take() returns false.
    void Cancel();
    bool Running() const { return thread_.joinable(); }

    /// The files with references, in the order they had. Returns false if the message belongs to a canceled run.
    bool Take(WPARAM run, std::vector<File>& files);

private:
    void Search(const std::stop_token& stop);

    Job job_;        ///< Its files are written by the threads, read after joining them.
    WPARAM run_ = 0; ///< Tells the messages of successive runs apart.
    std::jthread thread_;
};

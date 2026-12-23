#pragma once

#include <windows.h>

#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "TextFile.h"

/// The files that contain a text, by path, with the first place in each.
using ContentHits = std::unordered_map<std::wstring, TextPosition>;

/// Looks for a text in files, on threads of its own. Case is ignored.
class ContentSearch {
public:
    ~ContentSearch() { Cancel(); }

    /// Starts searching, instead of a search that is still running. When done, the window gets the
    /// message; Take() then returns the result.
    void Start(std::vector<std::wstring> files, const std::wstring& text, HWND window, UINT message);
    /// Stops after the files being read. The message may still arrive, but Take() returns false.
    void Cancel();
    bool Running() const { return thread_.joinable(); }

    /// Returns false if the message belongs to a canceled run.
    bool Take(WPARAM run, ContentHits& hits);

private:
    void Search(const std::wstring& text, const std::stop_token& stop);

    std::vector<std::wstring> files_;
    ContentHits hits_; ///< Written by the thread, read after joining it.
    WPARAM run_ = 0;   ///< Tells the messages of successive runs apart.
    std::jthread thread_;
};

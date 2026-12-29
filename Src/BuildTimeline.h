#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/// When each project of a build began and ended, read from the output of devenv.com.
///
/// Visual Studio writes a line when it starts a project, but none at its end, and all other lines of a project only come
/// after that. So each project writes a line of its own with the time, for which Variables() adds a target to it. If the
/// project fails, that line is missing.
class BuildTimeline {
public:
    enum class State { Running, Succeeded, Failed, Stopped };
    enum class Result { None, Running, Succeeded, Failed, Stopped };

    struct Project {
        std::wstring number; ///< As in "3>", which begins each of its lines.
        std::wstring name;
        double start = 0;    ///< In seconds since the start of the build.
        double end   = 0;    ///< Only once it is no longer running.
        double last  = 0;    ///< When its last line came; 0 if there was only that of the start.
        State state  = State::Running;
    };

    /// The environment that devenv.com needs. Writes a file for it into the folder; empty if that fails, and then the ends are
    /// known only roughly.
    static std::vector<std::pair<std::wstring, std::wstring>> Variables(const std::filesystem::path& folder);

    /// @param target  What each project does: Build, Rebuild or Clean.
    void Start(std::wstring target);
    /// @param line  Without its line end.
    /// @param time  When it came, in seconds since the start.
    /// @param now   The same as the clock tells it, in units of 100 ns since 1601.
    /// @return  Whether the line is only for this class and not for the user.
    bool Add(std::wstring_view line, double time, uint64_t now);
    void End(Result result, double time);

    /// First those that have ended, in that order, then the others in the order of their start.
    const std::vector<Project>& Projects() const { return projects_; }
    Result Outcome() const { return result_; }
    /// Of the whole build, once it has ended.
    double Duration() const { return duration_; }
    /// The most projects that ran at the same time.
    size_t MaxParallel() const { return maxParallel_; }
    /// Over the time from the start of the build.
    double AverageParallel(double now) const;
    std::wstring Summary(double now) const;

private:
    void Finish(const std::wstring& number, State state, double time);

    std::vector<Project> projects_;
    std::wstring target_;
    size_t ended_ = 0; ///< So many at the front.
    size_t maxParallel_ = 0;
    Result result_ = Result::None;
    double duration_ = 0;
};

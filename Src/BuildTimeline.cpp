#include "BuildTimeline.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cwctype>
#include <format>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

#include "BdsLib.h"
#include "BuildMessage.h"

namespace {

constexpr std::wstring_view kRule  = L"------";
constexpr std::wstring_view kEnded = L"CbprojEditor: ended ";
constexpr uint64_t kTicksTo1601    = 504'911'232'000'000'000; // .NET counts from the year 1

constexpr wchar_t kTargetsFile[]     = L"CbprojEditor.Build.targets";
constexpr wchar_t kTargetsVariable[] = L"ForceImportAfterCppTargets"; // Visual C++ imports this file into each project
constexpr wchar_t kNextVariable[]    = L"CbprojEditorNextTargets";    // the one that was there before

/// To rebuild runs all three targets, and then only the last line counts, as an error can come after the others.
constexpr std::string_view kTargets = R"xml(<Project xmlns="http://schemas.microsoft.com/developer/msbuild/2003">
  <!-- Written by CbprojEditor. Tells its build monitor when a project has ended. -->
  <Import Project="$(CbprojEditorNextTargets)" Condition="'$(CbprojEditorNextTargets)' != '' And Exists('$(CbprojEditorNextTargets)')" />
  <Target Name="CbprojEditorAfterClean" AfterTargets="Clean">
    <Message Importance="high" Text="CbprojEditor: ended Clean $([System.DateTime]::UtcNow.Ticks)" />
  </Target>
  <Target Name="CbprojEditorAfterBuild" AfterTargets="Build">
    <Message Importance="high" Text="CbprojEditor: ended Build $([System.DateTime]::UtcNow.Ticks)" />
  </Target>
  <Target Name="CbprojEditorAfterRebuild" AfterTargets="Rebuild">
    <Message Importance="high" Text="CbprojEditor: ended Rebuild $([System.DateTime]::UtcNow.Ticks)" />
  </Target>
</Project>
)xml";

std::wstring_view Trimmed(std::wstring_view text)
{
    const size_t first = text.find_first_not_of(L" \t\r");
    return first == std::wstring_view::npos ? std::wstring_view()
                                            : text.substr(first, text.find_last_not_of(L" \t\r") - first + 1);
}

/// 0 if the text does not begin with a number.
uint64_t Number(std::wstring_view text)
{
    uint64_t number = 0;
    for (size_t i = 0; i < text.size() && i < 19 && text[i] >= L'0' && text[i] <= L'9'; ++i) {
        number = number * 10 + static_cast<uint64_t>(text[i] - L'0');
    }
    return number;
}

/// "File.cpp(5,14): error C2065: ..." or "[bcc64x Error] ...". The word is the same in all languages.
bool IsError(std::wstring_view line)
{
    return line.find(L": error ") != std::wstring_view::npos || line.find(L": fatal error ") != std::wstring_view::npos ||
           line.find(L" Error] ") != std::wstring_view::npos;
}

/// A project that the solution leaves out for this configuration has a line like that of a start.
bool IsSkipped(std::wstring_view action)
{
    std::wstring text(action);
    std::ranges::transform(text, text.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return text.find(L"skipped") != std::wstring::npos || text.find(L"\u00FCbersprungen") != std::wstring::npos;
}

/// The name in "------ Build started: Project: Name, Configuration: Debug x64 ------", whatever the language; empty if the
/// line is something else.
std::wstring_view StartedProject(std::wstring_view line)
{
    if (line.size() < 2 * kRule.size() || !line.starts_with(kRule) || !line.ends_with(kRule)) {
        return {};
    }
    line = Trimmed(line.substr(kRule.size(), line.size() - 2 * kRule.size()));
    const size_t action = line.find(L':');
    const size_t name   = action == std::wstring_view::npos ? action : line.find(L':', action + 1);
    const size_t end    = line.rfind(L", "); // the name can have a comma, too
    if (name == std::wstring_view::npos || end == std::wstring_view::npos || end < name) {
        return {};
    }
    if (IsSkipped(line.substr(0, action))) {
        return {};
    }
    return Trimmed(line.substr(name + 1, end - name - 1));
}

} // namespace

std::vector<std::pair<std::wstring, std::wstring>> BuildTimeline::Variables(const std::filesystem::path& folder)
{
    const std::filesystem::path file = folder / kTargetsFile;
    std::string content;
    {
        std::ifstream in(file, std::ios::binary);
        content.assign(std::istreambuf_iterator<char>(in), {});
    }
    if (content != kTargets) {
        std::error_code error;
        std::filesystem::create_directories(folder, error);
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out << kTargets;
        out.close();
        if (!out) {
            return {};
        }
        // A file that is newer than what was built could make Visual Studio build all of it again.
        using namespace std::chrono;
        std::filesystem::last_write_time(file, clock_cast<file_clock>(sys_seconds(sys_days(2000y / 1 / 1))), error);
    }
    std::vector<std::pair<std::wstring, std::wstring>> variables{{kTargetsVariable, file.wstring()}};
    if (std::wstring before = EnvironmentVariable(kTargetsVariable); !before.empty() && before != file.wstring()) {
        variables.emplace_back(kNextVariable, std::move(before));
    }
    return variables;
}

void BuildTimeline::Start(std::wstring target)
{
    *this   = {};
    target_ = std::move(target);
    result_ = Result::Running;
}

bool BuildTimeline::Add(std::wstring_view line, double time, uint64_t now)
{
    const std::wstring number(BuildNumber(line));
    if (number.empty() || result_ != Result::Running) {
        return false;
    }
    line = Trimmed(line.substr(number.size() + 1));
    const auto project = std::ranges::find(projects_, number, &Project::number);
    if (project == projects_.end()) {
        if (const std::wstring_view name = StartedProject(line); !name.empty()) {
            projects_.push_back({number, std::wstring(name), time, 0, 0, State::Running});
            maxParallel_ = std::max(maxParallel_, projects_.size() - ended_);
        }
        return false;
    }
    if (line.starts_with(kEnded)) { // it can be the last one of many lines, so the time in it is better
        line = line.substr(kEnded.size());
        if (!line.starts_with(target_ + L' ')) {
            return true;
        }
        const uint64_t ticks = Number(line.substr(target_.size() + 1));
        const uint64_t ended = ticks > kTicksTo1601 ? ticks - kTicksTo1601 : now;
        const double ago     = ended < now ? static_cast<double>(now - ended) / 10'000'000 : 0;
        Finish(number, State::Succeeded, std::max(project->start, time - ago));
        return true;
    }
    project->last = time;
    // While more of its lines come, a failed one has not ended yet.
    if (project->state == State::Failed || (project->state == State::Running && IsError(line))) {
        Finish(number, State::Failed, time);
    }
    return false;
}

/// Also for one that has ended already, if its end turns out to be another one.
void BuildTimeline::Finish(const std::wstring& number, State state, double time)
{
    const auto found = std::ranges::find(projects_, number, &Project::number);
    if (found->state == State::Running) {
        ++ended_;
    }
    Project project = std::move(*found);
    project.state   = state;
    project.end     = time;
    projects_.erase(found);
    const auto ended = projects_.begin() + static_cast<std::ptrdiff_t>(ended_ - 1);
    projects_.insert(std::ranges::upper_bound(projects_.begin(), ended, time, {}, &Project::end), std::move(project));
}

void BuildTimeline::End(Result result, double time)
{
    while (ended_ < projects_.size()) {
        const Project project = projects_[ended_];
        if (result == Result::Stopped) {
            Finish(project.number, State::Stopped, time);
        } else { // without its line about the end
            Finish(project.number, result == Result::Succeeded ? State::Succeeded : State::Failed,
                   project.last > 0 ? project.last : time);
        }
    }
    result_   = result;
    duration_ = time;
}

double BuildTimeline::AverageParallel(double now) const
{
    double sum = 0;
    for (const Project& project : projects_) {
        sum += (project.state == State::Running ? now : project.end) - project.start;
    }
    return now > 0 ? sum / now : 0;
}

std::wstring BuildTimeline::Summary(double now) const
{
    const wchar_t* state = result_ == Result::Running     ? L"Building..."
                           : result_ == Result::Succeeded ? L"Succeeded."
                           : result_ == Result::Failed    ? L"Failed."
                                                          : L"Stopped.";
    return projects_.empty() ? std::wstring(state)
                             : std::format(L"{} Max. no. of parallel projects: {} (Avg. {:.1f})", state, maxParallel_,
                                           AverageParallel(now));
}

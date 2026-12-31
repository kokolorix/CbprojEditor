#pragma once

#include <windows.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

/// Asks Claude over the API of Anthropic, with the key of the user, see ClaudeKey.h.
namespace claude {

struct Model {
    const wchar_t* id;
    const wchar_t* name;
    const wchar_t* note;   ///< For the menu.
    bool canSkipThinking;
    bool fallback;         ///< Another model can take over what this one declines.
};
/// In the order of the menu; the first one is the default.
constexpr Model kModels[]{
    {L"claude-opus-5-6", L"Claude Opus 5.6", L"most capable", false, true},
    {L"claude-sonnet-5-6", L"Claude Sonnet 5.6", L"half the price", false, true},
    {L"claude-haiku-5-5", L"Claude Haiku 5.5", L"fastest and cheapest", true, false},
};
/// Nothing if it is none of them.
std::optional<size_t> FindModel(std::wstring_view id);

enum class Effort { Low, Medium, High };

/// One question without a history. The texts are in UTF-8.
struct Request {
    size_t model = 0;    ///< In kModels.
    std::string system;  ///< What Claude is to do.
    std::string text;    ///< The question itself.
    int maxTokens = 16000; ///< Of the answer, together with what Claude thinks before it.
    std::vector<std::string> stopSequences; ///< The answer ends before one of them.
    Effort effort = Effort::Medium;
    bool think = true;   ///< Without it the answer comes sooner, if the model can do that.
    std::string schema;  ///< A JSON schema that the answer has to follow; empty for free text.
    int retries = 2;     ///< If the API is overloaded.
};

struct Answer {
    std::string text;      ///< In UTF-8; what came so far if there is an error.
    std::wstring error;    ///< Empty if the answer is complete.
    bool cutOff = false;   ///< It ended at maxTokens, which is an error only with a schema.
    int inputTokens = 0;
    int outputTokens = 0;
};

/// The JSON that is sent for a request.
std::string BodyOf(const Request& request);

/// Puts the answer together from the events of the stream.
class AnswerReader {
public:
    /// Takes the next bytes, wherever they end.
    void Add(std::string_view bytes);
    /// At the end of the stream.
    Answer Finish(bool schema);

private:
    void OnEvent(std::string_view data);

    std::string rest_; ///< A line that is not complete yet.
    Answer answer_;
    std::wstring stop_; ///< The reason why the answer has ended.
};

/// Asks one question at a time, on a thread of its own.
class Client {
public:
    Client() = default;
    ~Client() { Cancel(); }
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    /// Asks, instead of a question that is still running. When there is an answer, the window gets the message; Take() then
    /// returns it. Without a key the answer is an error.
    void Start(Request request, HWND window, UINT message);
    /// Finds out whether a key works, which costs nothing. The answer is an error if it does not.
    void Check(std::wstring key, HWND window, UINT message);
    /// Closes the connection at once. The message may still arrive, but Take() returns false.
    void Cancel();
    bool Running() const { return thread_.joinable(); }

    /// Returns false if the message belongs to a canceled question.
    ///
    /// @param run  The wParam of the message.
    bool Take(WPARAM run, Answer& answer);

private:
    struct CloseInternet {
        void operator()(void* handle) const;
    };

    /// @param request  Nothing to check the key only.
    void Run(const std::stop_token& stop, const std::wstring& key, const std::optional<Request>& request);
    void Launch(std::optional<std::wstring> key, std::optional<Request> request, HWND window, UINT message);

    std::unique_ptr<void, CloseInternet> session_; ///< Stays, so that the next question finds the connection open.
    Answer answer_;  ///< Written by the thread, read after joining it.
    WPARAM run_ = 0; ///< Tells the messages of successive questions apart.
    std::jthread thread_;
};

} // namespace claude

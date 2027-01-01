// What helps with typing C++: the list of suggestions, the parameters of the function whose brackets are being filled in,
// and what the name under the mouse is.

#include "FileView.h"

#include <algorithm>
#include <utility>

#include "CppText.h"

namespace {

constexpr sptr_t kMinTyped = 2; // letters of a word from which on something is suggested

} // namespace

void FileView::SetKnowledge(Knowledge knowledge)
{
    knowledge_ = std::move(knowledge);
}

void FileView::SetAssistance(bool suggest, bool quickInfo)
{
    suggest_ = suggest;
    if (!suggest) {
        CloseAssistance();
    }
    quickInfo_ = quickInfo;
    UpdateDwellTime();
}

void FileView::UpdateDwellTime()
{
    sci_(SCI_SETMOUSEDWELLTIME, quickInfo_ || evaluate_ ? static_cast<uptr_t>(kDwellTime) : SC_TIME_FOREVER);
}

bool FileView::CanSuggest() const
{
    return HasText() && language_ == Language::Cpp && !sci_(SCI_GETREADONLY) && knowledge_.complete;
}

bool FileView::HasParameters() const
{
    return HasText() && language_ == Language::Cpp && knowledge_.call;
}

void FileView::CloseAssistance()
{
    KillTimer(hwnd_, kAssistTimer);
    suggestDue_ = callDue_ = false;
    list_.Close();
    CloseCall();
    hoverTip_.Close();
    DropContinuation();
    DropNextEdit();
}

/// The place in the line, as high as this, on the screen.
RECT FileView::PlaceOf(sptr_t position) const
{
    POINT point{static_cast<LONG>(sci_(SCI_POINTXFROMPOSITION, 0, position)),
                static_cast<LONG>(sci_(SCI_POINTYFROMPOSITION, 0, position))};
    ClientToScreen(editor_, &point);
    return {point.x, point.y, point.x, point.y + static_cast<LONG>(sci_(SCI_TEXTHEIGHT))};
}

/// Once all keys that wait are done.
void FileView::AssistSoon(bool& due)
{
    due = true;
    SetTimer(hwnd_, kAssistTimer, USER_TIMER_MINIMUM, nullptr);
}

void FileView::OnAssistTimer()
{
    KillTimer(hwnd_, kAssistTimer);
    if (std::exchange(callDue_, false)) {
        UpdateCall(false);
    }
    if (std::exchange(suggestDue_, false)) {
        FindSuggestions(false);
    }
}

/// A character was typed.
void FileView::OnCharacter(int character)
{
    if (!CanSuggest() || sci_(SCI_GETSELECTIONS) != 1) {
        return;
    }
    const sptr_t caret = sci_(SCI_GETCURRENTPOS);
    ContinueSoon();
    const bool word    = character >= 0x80 || cpp::IsWord(static_cast<char>(character));
    if (list_.Open()) {
        if (word) {
            UpdateSuggestions();
            return;
        }
        list_.Close();
    }
    suggestDue_ = false; // of the word before
    if (!suggest_) {
        return;
    }
    const char before = static_cast<char>(sci_(SCI_GETCHARAT, static_cast<uptr_t>(caret - 2)));
    if (word) {
        const sptr_t start = sci_(SCI_WORDSTARTPOSITION, static_cast<uptr_t>(caret), 1);
        const char first   = static_cast<char>(sci_(SCI_GETCHARAT, static_cast<uptr_t>(start)));
        if (caret - start >= kMinTyped && !(first >= '0' && first <= '9') &&
            sci_(SCI_WORDENDPOSITION, static_cast<uptr_t>(caret), 1) == caret) {
            AssistSoon(suggestDue_);
        }
    } else if (character == '.' || (character == '>' && before == '-') || (character == ':' && before == ':')) {
        AssistSoon(suggestDue_);
    } else if (character == '(' || character == ',') {
        AssistSoon(callDue_);
    }
}

/// The caret or the text has changed, or the text was scrolled.
void FileView::OnCaretMoved(bool scrolled)
{
    hoverTip_.Close();
    UpdateContinuation();
    UpdateNextEdit();
    if (list_.Open()) {
        UpdateSuggestions();
        if (scrolled && list_.Open()) {
            const sptr_t line  = sci_(SCI_LINEFROMPOSITION, suggestions_.begin);
            const sptr_t shown = sci_(SCI_VISIBLEFROMDOCLINE, static_cast<uptr_t>(line)) - sci_(SCI_GETFIRSTVISIBLELINE);
            if (shown < 0 || shown >= sci_(SCI_LINESONSCREEN)) {
                list_.Close();
            } else {
                list_.Place(PlaceOf(static_cast<sptr_t>(suggestions_.begin)));
            }
        }
    }
    if (callTip_.Open()) {
        AssistSoon(callDue_);
    }
}

/// Returns whether the key is one for the list or for the parameters.
bool FileView::OnAssistKey(WPARAM key)
{
    const bool control = GetKeyState(VK_CONTROL) < 0;
    const bool shift   = GetKeyState(VK_SHIFT) < 0;
    if (GetKeyState(VK_MENU) < 0) {
        return false;
    }
    if (key == VK_SPACE && control && language_ == Language::Cpp) {
        if (shift) {
            ShowParameters();
        } else {
            Suggest();
        }
        return true;
    }
    if (key == VK_RETURN && control && language_ == Language::Cpp) {
        list_.Close();
        if (shift) {
            SuggestEdit();
        } else {
            Continue();
        }
        return true;
    }
    if (control || shift) {
        return false;
    }
    if (key == VK_ESCAPE && (list_.Open() || callTip_.Open())) {
        suggestDue_ = false;
        if (list_.Open()) {
            list_.Close();
        } else {
            CloseCall();
        }
        return true;
    }
    if (key == VK_ESCAPE && (continuation_ || claude_.Running())) {
        DropContinuation();
        Tell({});
        return true;
    }
    if (key == VK_ESCAPE && (nextEdit_ || (editClient_.Running() && editAsked_))) {
        DismissNextEdit();
        return true;
    }
    if (list_.Open()) {
        if (key == VK_RETURN || key == VK_TAB) {
            return Commit(key == VK_TAB);
        }
        return list_.OnKey(key);
    }
    if (key == VK_TAB && continuation_) {
        TakeContinuation();
        return true;
    }
    if (key == VK_TAB && nextEdit_ && !editStale_ && sci_(SCI_GETSELECTIONEMPTY)) {
        TakeNextEdit();
        return true;
    }
    if (callTip_.Open() && call_.signatures.size() > 1 && (key == VK_UP || key == VK_DOWN)) {
        const size_t count = call_.signatures.size();
        signature_       = (signature_ + (key == VK_UP ? count - 1 : 1)) % count;
        signatureChosen_ = true;
        ShowCall();
        return true;
    }
    return false;
}

// --- Suggestions ---

void FileView::Suggest()
{
    if (HasText() && language_ == Language::Cpp && sci_(SCI_GETREADONLY)) {
        Notify(kReadOnly);
    } else if (CanSuggest()) {
        suggestDue_ = false;
        FindSuggestions(true);
    }
}

/// @param asked  By the user, who is told if there is nothing.
void FileView::FindSuggestions(bool asked)
{
    if (!CanSuggest() || sci_(SCI_GETSELECTIONS) != 1 || GetFocus() != editor_) {
        list_.Close();
        return;
    }
    const sptr_t caret = sci_(SCI_GETCURRENTPOS);
    suggestions_ = knowledge_.complete(static_cast<size_t>(caret), asked);
    filter_      = TextOf(static_cast<sptr_t>(suggestions_.begin), caret);
    found_       = filter_;
    std::vector<symbols::Completion>& items = suggestions_.items;
    if (items.empty() || (!asked && items.size() == 1 && items.front().name == filter_ && !suggestions_.arrow)) {
        list_.Close();
        if (items.empty() && (asked || suggestions_.member) && knowledge_.reading && knowledge_.reading()) {
            Tell(L"Nothing to suggest yet, as the files are still being read");
        } else if (asked) {
            Tell(L"There is nothing to suggest here");
        }
        return;
    }
    ShowSuggestions(items, asked);
}

void FileView::ShowSuggestions(std::vector<symbols::Completion> items, bool asked)
{
    const bool guess = filter_.empty() || (items.front().rank >= 2 && !asked);
    list_.Show(std::move(items), PlaceOf(static_cast<sptr_t>(suggestions_.begin)), guess, callTip_.Open());
}

/// The word has changed: what fits to it is chosen from what was found before, or it is looked for again.
void FileView::UpdateSuggestions()
{
    const sptr_t caret = sci_(SCI_GETCURRENTPOS);
    const auto begin   = static_cast<sptr_t>(suggestions_.begin);
    if (caret < begin || !sci_(SCI_GETSELECTIONEMPTY) || sci_(SCI_GETSELECTIONS) != 1 || caret - begin > 200) {
        list_.Close();
        return;
    }
    std::string typed = TextOf(begin, caret);
    if (typed == filter_) {
        return;
    }
    if (!std::ranges::all_of(typed, [](char c) { return cpp::IsWord(c); }) || (typed.empty() && !suggestions_.member)) {
        list_.Close();
        return;
    }
    filter_ = std::move(typed);
    if (!suggestions_.complete || !filter_.starts_with(found_)) {
        AssistSoon(suggestDue_);
        return;
    }
    std::vector<symbols::Completion> items;
    for (const symbols::Completion& item : suggestions_.items) {
        if (const std::optional<size_t> rank = symbols::Matches(item.name, filter_)) {
            items.push_back(item);
            items.back().rank = *rank;
        }
    }
    symbols::Sort(items, filter_);
    if (items.empty()) {
        list_.Close();
    } else {
        ShowSuggestions(std::move(items), false);
    }
}

/// Puts the selected name in place of the word.
///
/// @param always  Also what is only a guess.
/// @return Whether there was something to do. Otherwise the key is for the text.
bool FileView::Commit(bool always)
{
    if (std::exchange(suggestDue_, false)) { // the list is not up to date
        FindSuggestions(false);
    }
    const symbols::Completion* item = list_.Selected();
    const sptr_t caret = sci_(SCI_GETCURRENTPOS);
    const sptr_t end   = sci_(SCI_WORDENDPOSITION, static_cast<uptr_t>(caret), 1);
    auto begin         = static_cast<sptr_t>(suggestions_.begin);
    if (!item || (list_.Guess() && !always) || sci_(SCI_GETREADONLY) ||
        (!suggestions_.arrow && !always && item->name == TextOf(begin, end))) {
        list_.Close();
        return false;
    }
    std::string text = item->name;
    if (suggestions_.arrow) {
        begin = static_cast<sptr_t>(*suggestions_.arrow);
        text.insert(0, "->");
    }
    list_.Close();
    sci_(SCI_BEGINUNDOACTION);
    sci_(SCI_SETTARGETRANGE, static_cast<uptr_t>(begin), std::max(begin, end));
    sci_(SCI_REPLACETARGET, text.size(), text.data());
    sci_(SCI_ENDUNDOACTION);
    sci_(SCI_SETEMPTYSELECTION, static_cast<uptr_t>(begin) + text.size());
    sci_(SCI_CHOOSECARETX);
    sci_(SCI_SCROLLCARET);
    return true;
}

void FileView::OnCompletionChosen()
{
    Commit(true);
}

TextTip::Content FileView::OnDescribe(const symbols::Completion& item)
{
    return Describe(item.declaration, item.path, item.at, item.name);
}

/// As it is written in the file, otherwise as the index has it.
TextTip::Content FileView::Describe(const std::string& declaration, const std::filesystem::path& path, size_t at,
                                    const std::string& name) const
{
    symbols::Description description;
    if (!path.empty() && knowledge_.describe) {
        description = knowledge_.describe(path, at, name);
    }
    return {{}, FromUtf8(description.declaration.empty() ? declaration : description.declaration), {}, FromUtf8(description.comment)};
}

// --- Parameters ---

void FileView::ShowParameters()
{
    if (HasParameters()) {
        callDue_ = false;
        UpdateCall(true);
    }
}

/// @param asked  By the user, who is told if there is nothing.
void FileView::UpdateCall(bool asked)
{
    if (!HasParameters() || GetFocus() != editor_) {
        CloseCall();
        return;
    }
    const bool same = callTip_.Open();
    symbols::Call call = knowledge_.call(CaretPosition());
    if (call.signatures.empty()) {
        CloseCall();
        if (asked) {
            Tell(L"There is no function with parameters here");
        }
        return;
    }
    if (!same || call.open != call_.open || call.signatures.size() != call_.signatures.size()) {
        descriptions_.assign(call.signatures.size(), std::nullopt);
        signatureChosen_ = false;
        signature_       = 0;
    }
    call_ = std::move(call);
    if (!signatureChosen_) { // the first one that takes that many
        const auto fits = std::ranges::find_if(call_.signatures, [this](const symbols::Call::Signature& signature) {
            return signature.most >= std::max(call_.count, call_.argument + (call_.count > 0 ? 1 : 0));
        });
        signature_ = fits == call_.signatures.end() ? std::min(signature_, call_.signatures.size() - 1)
                                                    : static_cast<size_t>(fits - call_.signatures.begin());
    }
    ShowCall();
}

void FileView::ShowCall()
{
    const symbols::Call::Signature& signature = call_.signatures[signature_];
    std::optional<symbols::Description>& known = descriptions_[signature_];
    if (!known) {
        known = knowledge_.describe && !signature.path.empty()
                    ? knowledge_.describe(signature.path, signature.at, signature.name)
                    : symbols::Description();
        if (known->declaration.empty()) {
            known->declaration = signature.declaration;
        }
    }
    TextTip::Content content{{}, FromUtf8(known->declaration), {}, FromUtf8(known->comment)};
    if (!known->parameters.empty()) {
        // "..." takes all that follow
        const auto& [first, last] = known->parameters[std::min(call_.argument, known->parameters.size() - 1)];
        if (call_.argument < known->parameters.size() || known->declaration.compare(first, last - first, "...") == 0) {
            content.bold = {FromUtf8(known->declaration.substr(0, first)).size(), FromUtf8(known->declaration.substr(0, last)).size()};
        }
    }
    if (call_.signatures.size() > 1) {
        content.before = L"\u25B2 " + std::to_wstring(signature_ + 1) + L" of " + std::to_wstring(call_.signatures.size()) + L" \u25BC";
    }
    const sptr_t caret = sci_(SCI_GETCURRENTPOS);
    const auto open    = static_cast<sptr_t>(call_.open);
    RECT anchor        = PlaceOf(caret);
    if (sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(open)) == sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(caret))) {
        anchor.left = PlaceOf(open).left;
    }
    callTip_.Show(std::move(content), anchor, TextTip::Side::Above);
}

void FileView::CloseCall()
{
    callTip_.Close();
    callDue_ = false;
}

// --- Under the mouse ---

/// The place of a name, and what belongs to it on its left.
std::string FileView::ExpressionAt(sptr_t position) const
{
    constexpr sptr_t kMaxLength = 200;
    const auto [begin, end] = SelectionRange();
    const auto start = static_cast<sptr_t>(begin);
    const auto stop  = static_cast<sptr_t>(end);
    if (start < stop && position >= start && position <= stop) {
        return stop - start <= kMaxLength && LineAt(begin) == LineAt(end) ? TextOf(start, stop) : std::string();
    }
    const sptr_t line = sci_(SCI_POSITIONFROMLINE, LineAt(static_cast<size_t>(position)));
    const std::string text = TextOf(line, sci_(SCI_GETLINEENDPOSITION, LineAt(static_cast<size_t>(position))));
    const auto part = [&text](size_t at) {
        const auto c = static_cast<unsigned char>(text[at]);
        return c == '_' || (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
    };
    size_t last = static_cast<size_t>(position - line);
    while (last < text.size() && part(last)) {
        ++last;
    }
    size_t first = std::min(static_cast<size_t>(position - line), text.size());
    while (first > 0 && part(first - 1)) {
        --first;
    }
    if (first == last || (text[first] >= '0' && text[first] <= '9')) {
        return {};
    }
    for (;;) { // the objects before it
        const std::string_view before = std::string_view(text).substr(0, first);
        size_t at = first;
        if (before.ends_with("->") || before.ends_with("::")) {
            at -= 2;
        } else if (before.ends_with('.')) {
            at -= 1;
        } else {
            break;
        }
        while (at > 0 && text[at - 1] == ']') { // an element
            int depth = 0;
            do {
                --at;
                depth += text[at] == ']' ? 1 : text[at] == '[' ? -1 : 0;
            } while (at > 0 && depth > 0);
            if (depth != 0) {
                return {};
            }
        }
        const size_t name = at;
        while (at > 0 && part(at - 1)) {
            --at;
        }
        if (at == name) {
            if (before.ends_with("::")) { // a global one
                break;
            }
            return {}; // the result of a function, for example
        }
        first = at;
    }
    return text.substr(first, last - first);
}

/// Of the program that is being debugged. Returns false if there is none.
bool FileView::ShowValue(sptr_t position)
{
    const std::string expression = evaluate_ ? ExpressionAt(position) : std::string();
    if (expression.empty()) {
        return false;
    }
    const std::optional<debug::Variable> found = evaluate_(FromUtf8(expression));
    if (!found) {
        return false;
    }
    hoverTip_.Show({{}, found->name + L" = " + found->value, {}, found->type},
                   PlaceOf(sci_(SCI_WORDSTARTPOSITION, static_cast<uptr_t>(position), 1)), TextTip::Side::Below);
    return true;
}

void FileView::OnHover(sptr_t position)
{
    if (position < 0 || !HasText() || language_ != Language::Cpp || list_.Open() || symbolBar_.HasFocus() ||
        GetKeyState(VK_LBUTTON) < 0 || GetForegroundWindow() != GetAncestor(hwnd_, GA_ROOT)) {
        return;
    }
    if (ShowValue(position) || !quickInfo_ || !knowledge_.meaning) {
        return;
    }
    const symbols::Meaning meaning = knowledge_.meaning(static_cast<size_t>(position));
    if (meaning.declaration.empty()) {
        return;
    }
    TextTip::Content content = Describe(meaning.declaration, meaning.path, meaning.at, meaning.name);
    if (meaning.overloads > 0) {
        content.text += L"  (+" + std::to_wstring(meaning.overloads) + (meaning.overloads == 1 ? L" overload)" : L" overloads)");
    }
    hoverTip_.Show(std::move(content), PlaceOf(static_cast<sptr_t>(meaning.begin)), TextTip::Side::Below);
}

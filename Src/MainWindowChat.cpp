// The page with Claude, and what it gets from the open files.

#include "MainWindow.h"

#include <algorithm>
#include <array>
#include <format>
#include <utility>
#include <vector>

#include "ChatText.h"
#include "Clipboard.h"
#include "Symbols.h"
#include "TextFile.h"
#include "resource.h"

namespace {

constexpr size_t kMaxLength = 1024 * 1024; // more than Claude could read at once

/// These keys of the main window also work in the page; the page or the browser needs the others.
constexpr std::array kPageCommands{
    IDM_FILE_SAVE,        IDM_FILE_SETTINGS,    IDM_VIEW_PROJECTS, IDM_VIEW_FILESYSTEM, IDM_VIEW_SEARCHES,
    IDM_VIEW_WORKING_FILES, IDM_VIEW_CHANGES,   IDM_VIEW_CHAT,     IDM_VIEW_PROPERTIES, IDM_VIEW_LEFT,
    IDM_VIEW_BOTTOM,      IDM_VIEW_RIGHT,       IDM_PANE_NEXT,     IDM_PANE_PREVIOUS,   IDM_PROJECT_RUN,
    IDM_PROGRAMS_END,     IDM_BUILD_PROJECT,    IDM_REBUILD_PROJECT, IDM_BUILD_GROUP,   IDM_BUILD_STOP,
    IDM_SEARCH_UNITS,     IDM_FIND_SYMBOL,      IDM_REFERENCE_NEXT, IDM_REFERENCE_PREVIOUS};

/// The innermost function around a place in the text.
const symbols::Symbol* FunctionAt(const symbols::FileSymbols& file, size_t position)
{
    const symbols::Symbol* found = nullptr;
    for (const symbols::Symbol& symbol : file.symbols) {
        if (symbol.kind == symbols::Symbol::Kind::Function && symbol.begin <= position && position <= symbol.end &&
            (!found || symbol.begin >= found->begin)) {
            found = &symbol;
        }
    }
    return found;
}

} // namespace

/// @param id  Whether that is the selection, the function at the caret or the whole file.
void MainWindow::SendToChat(int id)
{
    if (Designing() || !editor_->file.HasText()) {
        return;
    }
    const FileView& file = editor_->file;
    chat::Excerpt excerpt{.file = file.Path()};
    if (id == IDM_CHAT_SELECTION) {
        excerpt.text = ToUtf8(file.SelectedText());
        if (excerpt.text.empty()) {
            SetStatus(L"Nothing is selected");
            return;
        }
        const auto [begin, end] = file.SelectionRange();
        excerpt.first = file.LineAt(begin) + 1;
        excerpt.last  = std::max(excerpt.first, file.LineAt(end - 1) + 1); // not the line below the last line end
    } else {
        excerpt.text = file.Text();
    }
    if (id == IDM_CHAT_FUNCTION) {
        const std::shared_ptr<symbols::FileSymbols> found = symbols::Parse(excerpt.file, excerpt.text);
        const symbols::Symbol* function = FunctionAt(*found, file.CaretPosition());
        if (!function) {
            SetStatus(L"The caret is not in a function");
            return;
        }
        size_t begin = function->begin;
        while (begin > 0 && (excerpt.text[begin - 1] == ' ' || excerpt.text[begin - 1] == '\t')) {
            --begin;
        }
        excerpt.name  = function->Label();
        excerpt.first = file.LineAt(function->begin) + 1;
        excerpt.last  = file.LineAt(function->end) + 1;
        excerpt.text  = excerpt.text.substr(begin, function->end - begin);
    }
    if (excerpt.text.size() > kMaxLength) {
        SetStatus(L"The text is too long for Claude, which gets up to 1 MB");
        return;
    }
    FocusPage(Page::Chat); // for a question about it
    SetStatus(L"Waiting for the page with Claude...");
    chat_.Send(chat::Format(excerpt));
}

void MainWindow::OnChatSent(bool sent, const std::string& text)
{
    if (sent) {
        SetStatus(L"Added to the message for Claude, which is not sent yet");
    } else if (CopyToClipboard(hwnd_, FromUtf8(text))) {
        SetStatus(L"The page has no input field, such as before signing in. The text is in the clipboard, Ctrl+V pastes it.");
    } else {
        SetStatus(L"The page has no input field, such as before signing in");
    }
}

bool MainWindow::OnChatKey(UINT key)
{
    static const std::vector<ACCEL> keys = [this] {
        const HACCEL table = LoadAcceleratorsW(instance_, MAKEINTRESOURCEW(IDR_MAIN));
        std::vector<ACCEL> all(static_cast<size_t>(CopyAcceleratorTableW(table, nullptr, 0)));
        CopyAcceleratorTableW(table, all.data(), static_cast<int>(all.size()));
        std::erase_if(all, [](const ACCEL& entry) {
            return std::ranges::find(kPageCommands, static_cast<int>(entry.cmd)) == kPageCommands.end();
        });
        return all;
    }();
    const auto down = [](int modifier) { return GetKeyState(modifier) < 0; };
    const BYTE modifiers = static_cast<BYTE>((down(VK_CONTROL) ? FCONTROL : 0) | (down(VK_SHIFT) ? FSHIFT : 0) |
                                             (down(VK_MENU) ? FALT : 0));
    const auto found = std::ranges::find_if(keys, [key, modifiers](const ACCEL& entry) {
        return entry.key == key && (entry.fVirt & (FCONTROL | FSHIFT | FALT)) == modifiers;
    });
    if (found == keys.end()) {
        return false;
    }
    PostMessageW(hwnd_, WM_COMMAND, MAKEWPARAM(found->cmd, 1), 0); // the browser waits for the answer
    return true;
}

void MainWindow::OnLeaveChat(bool forward)
{
    PostMessageW(hwnd_, WM_COMMAND, MAKEWPARAM(forward ? IDM_PANE_NEXT : IDM_PANE_PREVIOUS, 1), 0);
}

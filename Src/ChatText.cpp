#include "ChatText.h"

#include <algorithm>
#include <format>

#include "CodeStyles.h"
#include "Json.h"
#include "TextFile.h"

namespace {

/// As Markdown knows it; empty if it does not.
const char* MarkdownName(Language language)
{
    switch (language) {
    case Language::Cpp:
        return "cpp";
    case Language::Pascal:
        return "pascal";
    case Language::Xml:
        return "xml";
    case Language::Ini:
        return "ini";
    case Language::Batch:
        return "batch";
    case Language::PowerShell:
        return "powershell";
    default:
        return "";
    }
}

/// The text must not have such a line, as the block would end there.
std::string Fence(std::string_view text)
{
    size_t longest = 0;
    size_t length  = 0;
    for (const char c : text) {
        length  = c == '`' ? length + 1 : 0;
        longest = std::max(longest, length);
    }
    return std::string(std::max<size_t>(longest + 1, 3), '`');
}

/// With LF, and a space in each empty line: the editor of web pages, ProseMirror, drops those when it takes a pasted text.
std::string ForPage(std::string_view text)
{
    std::string result;
    result.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        const bool end = text[i] == '\n' || text[i] == '\r';
        if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n') {
            continue;
        }
        if (end && (result.empty() || result.back() == '\n')) {
            result += ' ';
        }
        result += end ? '\n' : text[i];
    }
    return result;
}

} // namespace

std::string chat::Format(const Excerpt& excerpt)
{
    std::string text = ForPage(excerpt.text);
    if (!text.ends_with('\n')) {
        text += '\n';
    }
    std::string title = "`" + ToUtf8(excerpt.file.filename().native()) + "`";
    if (excerpt.first != 0) {
        title += excerpt.first == excerpt.last ? std::format(", line {}", excerpt.first)
                                               : std::format(", lines {}-{}", excerpt.first, excerpt.last);
    }
    if (!excerpt.name.empty()) {
        title += ", `" + excerpt.name + "`";
    }
    const std::string fence = Fence(text);
    return title + ":\n" + fence + MarkdownName(LanguageOf(excerpt.file)) + "\n" + text + fence + "\n";
}

std::wstring chat::InsertScript(std::string_view text)
{
    // The editor of the page takes a pasted text itself. Changing its elements would not reach its model.
    constexpr const wchar_t* kScript = LR"js((function (text) {
    const visible = box => box && box.isContentEditable && box.getClientRects().length > 0;
    const box = [document.querySelector('[data-testid="chat-input"]'),
                 ...document.querySelectorAll('.ProseMirror, [contenteditable="true"][role="textbox"]')].find(visible);
    if (!box) {
        return 'wait';
    }
    box.focus();
    const end = document.createRange();
    end.selectNodeContents(box);
    end.collapse(false);
    const selection = getSelection();
    selection.removeAllRanges();
    selection.addRange(end);
    const update = () => document.dispatchEvent(new Event('selectionchange')); // the page learns of it too late otherwise
    update();
    if (box.innerText.trim() !== '' && !box.innerText.endsWith('\n')) {
        document.execCommand('insertParagraph');
        update();
    }
    const data = new DataTransfer();
    data.setData('text/plain', text);
    const paste = new ClipboardEvent('paste', {clipboardData: data, bubbles: true, cancelable: true});
    if (box.dispatchEvent(paste) && !document.execCommand('insertText', false, text)) {
        return 'failed';
    }
    if (box.innerText.endsWith('```')) { // what the user types has to go to the next line
        document.execCommand('insertParagraph');
    }
    return 'done';
})()js";
    return kScript + json::Quote(FromUtf8(text)) + L")";
}

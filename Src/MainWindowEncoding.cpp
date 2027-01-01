// The encoding of the file that is shown: the menu in the status bar, as in Visual Studio.

#include "MainWindow.h"

#include <commctrl.h>

#include <algorithm>
#include <format>
#include <string>
#include <utility>
#include <vector>

#include "Project.h"
#include "TextFile.h"
#include "Xml.h"

namespace {

constexpr wchar_t kTitle[] = L"Save with Encoding";
constexpr UINT kUtf16Le = 1200;
constexpr UINT kUtf16Be = 1201;

struct CodePage {
    UINT number;
    const wchar_t* name;
};
constexpr CodePage kCodePages[]{
    {1252, L"Western European"}, {1250, L"Central European"}, {1251, L"Cyrillic"},
    {1253, L"Greek"},            {1254, L"Turkish"},          {1255, L"Hebrew"},
    {1256, L"Arabic"},           {1257, L"Baltic"},           {1258, L"Vietnamese"},
    {932, L"Japanese"},          {936, L"Simplified Chinese"}, {949, L"Korean"},
    {950, L"Traditional Chinese"}, {850, L"DOS, Western European"}, {437, L"DOS, United States"},
};

/// An encoding to choose from.
struct Choice {
    UINT codePage = CP_UTF8;
    bool byteOrderMark = false;
    std::wstring text; ///< In the menu.
};

Choice Unicode(UINT codePage, bool byteOrderMark)
{
    TextFile file;
    file.codePage      = codePage;
    file.byteOrderMark = byteOrderMark;
    return {codePage, byteOrderMark, EncodingName(file)};
}

/// That of Windows is the first one.
std::vector<Choice> AnsiChoices()
{
    std::vector<Choice> choices;
    const UINT system = GetACP();
    for (const CodePage& page : kCodePages) {
        if (IsValidCodePage(page.number)) {
            choices.push_back({page.number, false, std::format(L"{} ({})", page.name, page.number)});
        }
    }
    const auto own = std::ranges::find(choices, system, &Choice::codePage);
    if (own != choices.end()) {
        std::rotate(choices.begin(), own, own + 1);
    } else if (system != CP_UTF8) {
        choices.insert(choices.begin(), {system, false, std::format(L"ANSI ({})", system)});
    }
    return choices;
}

bool IsForm(const std::filesystem::path& file)
{
    return EqualNoCase(file.extension().native(), L".dfm");
}

/// Of the first character that the code page does not have, from 1.
size_t LineOfDifference(std::string_view text, std::string_view possible)
{
    const auto at = std::ranges::mismatch(text, possible).in1;
    return static_cast<size_t>(std::count(text.begin(), at, '\n')) + 1;
}

} // namespace

/// Where the menu opens after a click in the description of the file, in screen coordinates; nothing if the click was
/// beside the encoding.
///
/// @param x  In the status bar.
std::optional<POINT> MainWindow::EncodingCorner(int x) const
{
    if (Designing() || !editor_->file.HasText()) {
        return std::nullopt;
    }
    const std::wstring text = editor_->file.Description();
    const auto [begin, end] = editor_->file.EncodingPlace();
    HDC dc = GetDC(status_);
    const HGDIOBJ previous = SelectObject(dc, font_);
    SIZE before{};
    SIZE after{};
    GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(begin), &before);
    GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(end), &after);
    SelectObject(dc, previous);
    ReleaseDC(status_, dc);

    RECT part{};
    SendMessageW(status_, SB_GETRECT, kDescriptionPart, reinterpret_cast<LPARAM>(&part));
    const int left = part.left + Scale(3); // where the text begins
    const int slop = Scale(5);
    if (begin == end || x < left + before.cx - slop || x > left + after.cx + slop) {
        return std::nullopt;
    }
    POINT corner{left + before.cx - slop, part.top};
    ClientToScreen(status_, &corner);
    return corner;
}

void MainWindow::ShowEncodingMenu(POINT corner)
{
    FinishEditing();
    const std::filesystem::path path = editor_->file.Path();
    const TextFile present = editor_->file.Encoding();
    const bool form    = IsForm(path);
    const bool project = AffectsTree(path);

    constexpr UINT kDetect = 1;
    constexpr UINT kReopen = 100;
    constexpr UINT kSave   = 200;
    std::vector<Choice> reopen{Unicode(CP_UTF8, false)};
    std::vector<Choice> save{Unicode(CP_UTF8, true)};
    if (!form) {
        save.insert(save.begin(), Unicode(CP_UTF8, false));
    }
    std::vector<Choice> ansi = AnsiChoices();
    reopen.insert(reopen.end(), ansi.begin(), ansi.end());
    if (form) {
        ansi.resize(GetACP() == CP_UTF8 ? 0 : 1);
    } else if (!project) {
        save.push_back(Unicode(kUtf16Le, true));
        save.push_back(Unicode(kUtf16Be, true));
    }
    if (!project) {
        save.insert(save.end(), ansi.begin(), ansi.end());
    }

    const auto fill = [&present](HMENU menu, const std::vector<Choice>& choices, UINT first, bool marks) {
        bool unicode = true;
        for (size_t i = 0; i < choices.size(); ++i) {
            const Choice& choice = choices[i];
            const bool still = choice.codePage == CP_UTF8 || choice.codePage == kUtf16Le || choice.codePage == kUtf16Be;
            if (std::exchange(unicode, still) && !still) {
                AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            }
            const UINT id = first + static_cast<UINT>(i);
            AppendMenuW(menu, MF_STRING, id, choice.text.c_str());
            if (choice.codePage == present.codePage && (!marks || choice.byteOrderMark == present.byteOrderMark)) {
                CheckMenuRadioItem(menu, id, id, id, MF_BYCOMMAND);
            }
        }
    };
    HMENU reopenMenu = CreatePopupMenu();
    AppendMenuW(reopenMenu, MF_STRING | (present.chosen ? MF_ENABLED : MF_GRAYED), kDetect, L"&Detect Automatically");
    AppendMenuW(reopenMenu, MF_SEPARATOR, 0, nullptr);
    fill(reopenMenu, reopen, kReopen, false);
    HMENU saveMenu = CreatePopupMenu();
    fill(saveMenu, save, kSave, true);

    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_POPUP | (form || project ? MF_GRAYED : MF_ENABLED), reinterpret_cast<UINT_PTR>(reopenMenu),
                L"&Reopen with Encoding");
    AppendMenuW(menu, MF_POPUP | (editor_->file.CanRecode() ? MF_ENABLED : MF_GRAYED),
                reinterpret_cast<UINT_PTR>(saveMenu), L"&Save with Encoding");
    const auto command = static_cast<UINT>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_BOTTOMALIGN,
                                                          corner.x, corner.y, 0, hwnd_, nullptr));
    DestroyMenu(menu); // with the others
    if (path.native() != editor_->file.Path()) {
        return;
    }
    if (command == kDetect) {
        ReopenWithEncoding(std::nullopt);
    } else if (command >= kSave && command - kSave < save.size()) {
        SaveWithEncoding(save[command - kSave].codePage, save[command - kSave].byteOrderMark);
    } else if (command >= kReopen && command - kReopen < reopen.size()) {
        ReopenWithEncoding(reopen[command - kReopen].codePage);
    }
}

/// Shows the bytes of the file, also those that are not saved yet, in another code page. They stay as they are.
///
/// @param codePage  Nothing to find it out from the content.
void MainWindow::ReopenWithEncoding(std::optional<UINT> codePage)
{
    CommitText();
    const std::filesystem::path path = editor_->file.Path();
    const std::string& bytes = editor_->file.Bytes();
    const TextFile file = codePage ? DecodeTextFile(bytes, *codePage) : DecodeTextFile(bytes);
    if (!file.error.empty()) { // it would take the place of the text
        SetStatus(path.filename().wstring() + L" has no text in this encoding");
        MessageBeep(MB_OK);
        return;
    }
    KeepBreakpoints(*editor_);
    ChooseCodePage(path, codePage);
    editor_->file.Reread();
    parsed_.erase(path.native());
    ShowOriginals(true);
    ShowFileStatus();
    SetStatus(editor_->file.CanRecode() || !editor_->editable
                  ? path.filename().wstring() + L" is shown as " + EncodingName(editor_->file.Encoding())
                  : editor_->file.ReadOnlyReason());
}

/// Writes the text in another encoding, which is a step to undo, and saves as the command for that does.
void MainWindow::SaveWithEncoding(UINT codePage, bool byteOrderMark)
{
    CommitText();
    if (!editor_->file.CanRecode()) {
        SetStatus(editor_->file.ReadOnlyReason());
        return;
    }
    const std::filesystem::path path = editor_->file.Path();
    const std::string text = editor_->file.Text();
    TextFile target;
    target.codePage      = codePage;
    target.byteOrderMark = byteOrderMark;
    const std::wstring name = EncodingName(target);
    if (const std::string possible = Encodable(text, codePage); possible != text) {
        const std::wstring question =
            std::format(L"{} does not have all characters of {}, the first one of them in line {}.\n\n"
                        L"Save the file with a question mark for each of these characters?",
                        name, path.filename().wstring(), LineOfDifference(text, possible));
        if (MessageBoxW(hwnd_, question.c_str(), kTitle, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) {
            return;
        }
    }
    // With a byte order mark the content tells it. Forms and projects are read by others that know nothing of a choice.
    const std::optional<UINT> chosen =
        byteOrderMark || IsForm(path) || AffectsTree(path) ? std::nullopt : std::optional(codePage);
    try {
        std::string before = edited_.Open(path, TextHash(editor_->file.Bytes()));
        std::string after  = EncodeTextFile(text, target);
        if (after == before) { // such as ASCII alone; only what is typed from now on will differ
            ChooseCodePage(path, chosen);
            editor_->file.Reread();
        } else {
            KeepBreakpoints(*editor_);
            std::vector<EditedFiles::Edit> edits;
            edits.push_back({path, std::move(before), std::move(after),
                             EditedFiles::Edit::CodePages{ChosenCodePage(path), chosen}});
            edited_.Change(std::move(edits));
            ShowFile(*editor_, path, editor_->editable);
            if (AffectsTree(path)) {
                ShowEdited(path);
            }
        }
    } catch (const xml::Error& error) {
        MessageBoxW(hwnd_, error.Message().c_str(), kTitle, MB_OK | MB_ICONERROR);
        return;
    }
    if (Document* document = documents_.At(documents_.Find(path))) {
        document->preview = false;
    }
    ShowOtherEditors();
    const bool saved = Save();
    ShowOriginals(true);
    ShowFileStatus();
    if (saved && !edited_.Modified(path)) {
        SetStatus(L"Saved " + path.filename().wstring() + L" as " + name);
    }
}

#include "ImagesDialog.h"

#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <format>
#include <iterator>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "Project.h"
#include "TextFile.h"
#include "Theme.h"
#include "Vcl.h"
#include "Xml.h"
#include "resource.h"

using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kNone[]   = L"None";
constexpr wchar_t kCustom[] = L"Custom...";

struct Dialog {
    const std::wstring& title;
    images::Strip strip;
    const std::function<bool(const images::Strip&)>& apply;
    bool changed  = false;
    bool updating = false; ///< The controls are being filled.
    bool dragging = false;
    images::Handle shown{}; ///< The images as the list shows them.
};

HWND ListOf(HWND hwnd)
{
    return GetDlgItem(hwnd, IDC_IMAGES_LIST);
}

int Scaled(HWND hwnd, int value)
{
    return MulDiv(value, static_cast<int>(GetDpiForWindow(hwnd)), USER_DEFAULT_SCREEN_DPI);
}

std::set<size_t> SelectedImages(HWND hwnd)
{
    std::set<size_t> selected;
    for (int i = -1; (i = ListView_GetNextItem(ListOf(hwnd), i, LVNI_SELECTED)) >= 0;) {
        selected.insert(static_cast<size_t>(i));
    }
    return selected;
}

/// The one whose options are shown; nothing if there are several.
std::optional<size_t> SingleImage(HWND hwnd)
{
    const std::set<size_t> selected = SelectedImages(hwnd);
    return selected.size() == 1 ? std::optional(*selected.begin()) : std::nullopt;
}

/// Draws an image on the background, enlarged by whole steps or made smaller so that it fits.
RECT DrawImage(HDC dc, const RECT& area, const images::Strip& strip, size_t index, int largest)
{
    const SIZE size = strip.Size();
    const int width  = area.right - area.left;
    const int height = area.bottom - area.top;
    int w = size.cx;
    int h = size.cy;
    if (w > width || h > height) {
        const double factor = std::min(static_cast<double>(width) / w, static_cast<double>(height) / h);
        w = std::max(1, static_cast<int>(w * factor));
        h = std::max(1, static_cast<int>(h * factor));
    } else {
        const int factor = std::clamp(std::min(width / w, height / h), 1, largest);
        w *= factor;
        h *= factor;
    }
    const HDC memory     = CreateCompatibleDC(dc);
    const HBITMAP bitmap = CreateCompatibleBitmap(dc, size.cx, size.cy);
    const HGDIOBJ former = SelectObject(memory, bitmap);
    const RECT all{0, 0, size.cx, size.cy};
    FillRect(memory, &all, Theme::Brush(Theme::Colors().window));
    ImageList_DrawEx(strip.Handle(), static_cast<int>(index), memory, 0, 0, 0, 0, CLR_NONE, CLR_NONE, ILD_TRANSPARENT);
    const RECT place{area.left + (width - w) / 2, area.top + (height - h) / 2, area.left + (width - w) / 2 + w,
                     area.top + (height - h) / 2 + h};
    SetStretchBltMode(dc, w < size.cx ? HALFTONE : COLORONCOLOR);
    StretchBlt(dc, place.left, place.top, w, h, memory, 0, 0, size.cx, size.cy, SRCCOPY);
    SelectObject(memory, former);
    DeleteObject(bitmap);
    DeleteDC(memory);
    return place;
}

/// The size in which the list shows the images.
int ShownSize(HWND hwnd, const Dialog& dialog)
{
    const SIZE size = dialog.strip.Size();
    return Scaled(hwnd, std::clamp(static_cast<int>(std::max(size.cx, size.cy)), 24, 48));
}

void MakeShown(HWND hwnd, Dialog& dialog)
{
    const int size = ShownSize(hwnd, dialog);
    const int count = static_cast<int>(dialog.strip.Count());
    images::Handle shown(ImageList_Create(size, size, ILC_COLOR24, count, 8));
    const HDC screen     = GetDC(nullptr);
    const HDC dc         = CreateCompatibleDC(screen);
    // Without an alpha, which the list would take for a transparency.
    BITMAPINFO format{};
    format.bmiHeader = {sizeof(format.bmiHeader), size, size, 1, 24, BI_RGB};
    void* bits = nullptr;
    const HBITMAP bitmap = CreateDIBSection(nullptr, &format, DIB_RGB_COLORS, &bits, nullptr, 0);
    for (int i = 0; i < count; ++i) {
        const HGDIOBJ former = SelectObject(dc, bitmap);
        const RECT area{0, 0, size, size};
        FillRect(dc, &area, Theme::Brush(Theme::Colors().window));
        DrawImage(dc, area, dialog.strip, static_cast<size_t>(i), std::max(1, Scaled(hwnd, 1)));
        SelectObject(dc, former);
        ImageList_Add(shown.get(), bitmap, nullptr);
    }
    DeleteObject(bitmap);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    ListView_SetImageList(ListOf(hwnd), shown.get(), LVSIL_NORMAL);
    dialog.shown = std::move(shown); // the list uses the former one no more
}

std::wstring NameOf(const std::optional<COLORREF>& color)
{
    if (!color) {
        return kNone;
    }
    for (const auto& [name, value] : vcl::ColorNames()) {
        if (value == *color) {
            return name;
        }
    }
    return std::format(L"${:08X}", *color); // as in C++Builder
}

void ShowColor(HWND combo, const std::optional<COLORREF>& color)
{
    const std::wstring name = NameOf(color);
    int index = ComboBox_FindStringExact(combo, -1, name.c_str());
    if (index < 0) { // a color without a name stands above the last line
        index = ComboBox_InsertString(combo, ComboBox_GetCount(combo) - 1, name.c_str());
    }
    ComboBox_SetCurSel(combo, index);
}

void ShowOptions(HWND hwnd, Dialog& dialog)
{
    dialog.updating = true;
    const std::optional<size_t> image = SingleImage(hwnd);
    const images::Options options = image ? dialog.strip.At(*image) : images::Options{};
    ShowColor(GetDlgItem(hwnd, IDC_IMAGES_TRANSPARENT), options.transparent);
    ShowColor(GetDlgItem(hwnd, IDC_IMAGES_FILL), options.fill);
    CheckRadioButton(hwnd, IDC_IMAGES_FIT, IDC_IMAGES_FIT_LAST, IDC_IMAGES_FIT + static_cast<int>(options.fit));

    const bool any = !SelectedImages(hwnd).empty();
    const HWND focus = GetFocus();
    for (const auto& [id, possible] : std::initializer_list<std::pair<int, bool>>{{IDC_IMAGES_TRANSPARENT, options.canTransparent},
                                                                                  {IDC_IMAGES_FILL, options.canFill},
                                                                                  {IDC_IMAGES_FIT, options.canFit},
                                                                                  {IDC_IMAGES_FIT + 1, options.canFit},
                                                                                  {IDC_IMAGES_FIT_LAST, options.canFit},
                                                                                  {IDC_IMAGES_REPLACE, any},
                                                                                  {IDC_IMAGES_DELETE, any},
                                                                                  {IDC_IMAGES_CLEAR, dialog.strip.Count() > 0},
                                                                                  {IDC_IMAGES_EXPORT, dialog.strip.Count() > 0},
                                                                                  {IDC_IMAGES_APPLY, dialog.changed}}) {
        const HWND control = GetDlgItem(hwnd, id);
        if (!possible && control == focus) {
            SendMessageW(hwnd, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(ListOf(hwnd)), TRUE);
        }
        EnableWindow(control, possible);
    }
    InvalidateRect(GetDlgItem(hwnd, IDC_IMAGES_PREVIEW), nullptr, TRUE);
    dialog.updating = false;
}

/// Shows all images anew.
void ShowImages(HWND hwnd, Dialog& dialog, const std::set<size_t>& selected)
{
    const HWND list = ListOf(hwnd);
    dialog.updating = true;
    SetWindowRedraw(list, FALSE);
    MakeShown(hwnd, dialog);
    const int count = static_cast<int>(dialog.strip.Count());
    while (ListView_GetItemCount(list) > count) {
        ListView_DeleteItem(list, ListView_GetItemCount(list) - 1);
    }
    for (int i = ListView_GetItemCount(list); i < count; ++i) {
        std::wstring text = std::to_wstring(i);
        LVITEMW item{LVIF_TEXT | LVIF_IMAGE, i};
        item.iImage  = i;
        item.pszText = text.data();
        ListView_InsertItem(list, &item);
    }
    ListView_SetItemState(list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    for (const size_t index : selected) {
        const int i = static_cast<int>(index);
        ListView_SetItemState(list, i, LVIS_SELECTED | (index == *selected.begin() ? LVIS_FOCUSED : 0), LVIS_SELECTED | LVIS_FOCUSED);
    }
    SetWindowRedraw(list, TRUE);
    if (!selected.empty()) {
        ListView_EnsureVisible(list, static_cast<int>(*selected.rbegin()), FALSE);
    }
    InvalidateRect(list, nullptr, TRUE);
    SetDlgItemTextW(hwnd, IDC_IMAGES_COUNT, std::format(L"{} image{}, {} x {} pixels", count, count == 1 ? L"" : L"s",
                                                       dialog.strip.Size().cx, dialog.strip.Size().cy).c_str());
    dialog.updating = false;
    ShowOptions(hwnd, dialog);
}

void Complain(HWND hwnd, const std::wstring& message)
{
    MessageBoxW(hwnd, message.c_str(), L"Images", MB_OK | MB_ICONWARNING);
}

std::vector<std::filesystem::path> AskFiles(HWND hwnd, const wchar_t* title)
{
    std::vector<std::filesystem::path> files;
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
        return files;
    }
    const COMDLG_FILTERSPEC filters[]{{L"Pictures (*.bmp;*.ico;*.png;*.jpg;*.jpeg;*.gif)", L"*.bmp;*.ico;*.png;*.jpg;*.jpeg;*.gif"},
                                      {L"All files (*.*)", L"*.*"}};
    dialog->SetFileTypes(ARRAYSIZE(filters), filters);
    dialog->SetTitle(title);
    FILEOPENDIALOGOPTIONS options{};
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_ALLOWMULTISELECT | FOS_FILEMUSTEXIST);
    ComPtr<IShellItemArray> items;
    DWORD count = 0;
    if (dialog->Show(hwnd) != S_OK || FAILED(dialog->GetResults(&items)) || FAILED(items->GetCount(&count))) {
        return files;
    }
    for (DWORD i = 0; i < count; ++i) {
        ComPtr<IShellItem> item;
        wchar_t* path = nullptr;
        if (SUCCEEDED(items->GetItemAt(i, &item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
            files.emplace_back(path);
            CoTaskMemFree(path);
        }
    }
    return files;
}

/// Asks whether a picture is to be divided. The answer can be meant for all that follow.
bool AskSplit(HWND hwnd, const std::wstring& file, int parts, bool several, std::optional<bool>& all)
{
    if (all) {
        return *all;
    }
    enum { kYesToAll = 100, kNoToAll };
    const std::wstring question = std::format(L"{} is larger than an image of the list. Divide it into {} images?", file, parts);
    const TASKDIALOG_BUTTON buttons[]{{kYesToAll, L"Yes to &All"}, {kNoToAll, L"N&o to All"}};
    TASKDIALOGCONFIG config{sizeof(config)};
    config.hwndParent       = hwnd;
    config.dwFlags          = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    config.dwCommonButtons  = TDCBF_YES_BUTTON | TDCBF_NO_BUTTON;
    config.pszWindowTitle   = L"Add Images";
    config.pszContent       = question.c_str();
    config.cButtons         = several ? ARRAYSIZE(buttons) : 0;
    config.pButtons         = several ? buttons : nullptr;
    config.nDefaultButton   = IDYES;
    int answer = IDNO;
    TaskDialogIndirect(&config, &answer, nullptr, nullptr);
    if (answer == kYesToAll || answer == kNoToAll) {
        all = answer == kYesToAll;
    }
    return answer == IDYES || answer == kYesToAll;
}

/// Adds files behind the selected image, or in place of the selected ones.
void Add(HWND hwnd, Dialog& dialog, bool replace)
{
    const std::set<size_t> selected = SelectedImages(hwnd);
    if (replace && selected.empty()) {
        return;
    }
    const std::vector<std::filesystem::path> files = AskFiles(hwnd, replace ? L"Replace Images" : L"Add Images");
    std::vector<std::shared_ptr<const images::Picture>> pictures;
    std::wstring problems;
    std::optional<bool> all;
    const SIZE size = dialog.strip.Size();
    for (const std::filesystem::path& file : files) {
        try {
            images::Picture picture = images::LoadPicture(file, size);
            const auto times = [](int whole, int part) { return whole > part && whole % part == 0 ? whole / part : 1; };
            const int parts = picture.fixed ? 1 : times(picture.width, size.cx) * times(picture.height, size.cy);
            if (parts > 1 && AskSplit(hwnd, file.filename().wstring(), parts, files.size() > 1, all)) {
                for (images::Picture& part : images::Split(picture, size)) {
                    pictures.push_back(std::make_shared<images::Picture>(std::move(part)));
                }
            } else {
                pictures.push_back(std::make_shared<images::Picture>(std::move(picture)));
            }
        } catch (const xml::Error& error) {
            problems += (problems.empty() ? L"" : L"\n") + file.filename().wstring() + L": " + error.Message();
        }
    }
    if (!pictures.empty()) {
        size_t at = selected.empty() ? dialog.strip.Count() : *selected.begin() + (replace ? 0 : 1);
        if (replace) {
            dialog.strip.Remove(selected);
        }
        dialog.changed = true;
        try {
            for (const auto& picture : pictures) {
                dialog.strip.Insert(at, picture);
                ++at;
            }
        } catch (const xml::Error& error) {
            problems = error.Message();
        }
        ShowImages(hwnd, dialog, at > 0 ? std::set{at - 1} : std::set<size_t>());
    }
    if (!problems.empty()) {
        Complain(hwnd, problems);
    }
}

void Delete(HWND hwnd, Dialog& dialog)
{
    const std::set<size_t> selected = SelectedImages(hwnd);
    if (selected.empty()) {
        return;
    }
    dialog.strip.Remove(selected);
    dialog.changed = true;
    const size_t next = *selected.begin();
    const size_t count = dialog.strip.Count();
    ShowImages(hwnd, dialog, count == 0 ? std::set<size_t>() : std::set{std::min(next, count - 1)});
}

/// One file with the selected images, or with all if there are none.
void Export(HWND hwnd, const Dialog& dialog)
{
    std::set<size_t> chosen = SelectedImages(hwnd);
    if (chosen.empty()) {
        for (size_t i = 0; i < dialog.strip.Count(); ++i) {
            chosen.insert(i);
        }
    }
    ComPtr<IFileSaveDialog> save;
    if (chosen.empty() || FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&save)))) {
        return;
    }
    const COMDLG_FILTERSPEC filter{L"Bitmaps (*.bmp)", L"*.bmp"};
    save->SetFileTypes(1, &filter);
    save->SetDefaultExtension(L"bmp");
    save->SetTitle(L"Export Images");
    ComPtr<IShellItem> item;
    wchar_t* path = nullptr;
    if (save->Show(hwnd) != S_OK || FAILED(save->GetResult(&item)) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        return;
    }
    const std::filesystem::path file = path;
    CoTaskMemFree(path);
    if (const std::wstring error = WriteFileBytes(file, dialog.strip.Export(chosen)); !error.empty()) {
        Complain(hwnd, error);
    }
}

bool Apply(HWND hwnd, Dialog& dialog)
{
    if (dialog.changed) {
        if (!dialog.apply(dialog.strip)) {
            Complain(hwnd, L"The form could not be changed.");
            return false;
        }
        dialog.changed = false;
        ShowOptions(hwnd, dialog);
    }
    return true;
}

void Choose(HWND hwnd, Dialog& dialog, const images::Options& options)
{
    const std::optional<size_t> image = SingleImage(hwnd);
    if (!image) {
        return;
    }
    dialog.strip.Choose(*image, options);
    dialog.changed = true;
    ShowImages(hwnd, dialog, {*image});
}

void ChooseColor(HWND hwnd, Dialog& dialog, int id)
{
    const std::optional<size_t> image = SingleImage(hwnd);
    if (!image) {
        return;
    }
    images::Options options = dialog.strip.At(*image);
    std::optional<COLORREF>& color = id == IDC_IMAGES_FILL ? options.fill : options.transparent;
    const HWND combo = GetDlgItem(hwnd, id);
    std::array<wchar_t, 80> text{};
    const int index = ComboBox_GetCurSel(combo);
    if (index < 0 || ComboBox_GetLBTextLen(combo, index) >= static_cast<int>(text.size())) {
        return;
    }
    ComboBox_GetLBText(combo, index, text.data());
    if (std::wstring_view(text.data()) == kCustom) {
        static COLORREF custom[16]{};
        CHOOSECOLORW choose{sizeof(choose)};
        choose.hwndOwner    = hwnd;
        choose.rgbResult    = color.value_or(0);
        choose.lpCustColors = custom;
        choose.Flags        = CC_RGBINIT | CC_FULLOPEN;
        if (!ChooseColorW(&choose)) {
            ShowOptions(hwnd, dialog);
            return;
        }
        color = choose.rgbResult;
    } else {
        color = std::wstring_view(text.data()) == kNone ? std::nullopt : vcl::ParseColor(text.data());
    }
    Choose(hwnd, dialog, options);
}

RECT PreviewArea(HWND hwnd)
{
    RECT area{};
    GetClientRect(GetDlgItem(hwnd, IDC_IMAGES_PREVIEW), &area);
    InflateRect(&area, -Scaled(hwnd, 4), -Scaled(hwnd, 4));
    return area;
}

/// The control lets the mouse through to the dialog.
bool IsOnPreview(HWND hwnd, POINT point)
{
    RECT place{};
    GetWindowRect(GetDlgItem(hwnd, IDC_IMAGES_PREVIEW), &place);
    MapWindowPoints(nullptr, hwnd, reinterpret_cast<POINT*>(&place), 2);
    return PtInRect(&place, point);
}

/// A click on the large image chooses the color there as the transparent one.
void PickTransparent(HWND hwnd, Dialog& dialog, POINT point)
{
    const std::optional<size_t> image = SingleImage(hwnd);
    if (!image || !dialog.strip.At(*image).canTransparent) {
        return;
    }
    images::Options options = dialog.strip.At(*image);
    const HWND preview = GetDlgItem(hwnd, IDC_IMAGES_PREVIEW);
    MapWindowPoints(hwnd, preview, &point, 1);
    const HDC screen    = GetDC(preview);
    const HDC dc        = CreateCompatibleDC(screen);
    const RECT place    = DrawImage(dc, PreviewArea(hwnd), dialog.strip, *image, 16);
    DeleteDC(dc);
    ReleaseDC(preview, screen);
    if (!PtInRect(&place, point)) {
        return;
    }
    // In the picture itself, as what is transparent by now shows only the background.
    const SIZE size = dialog.strip.Size();
    const images::Picture& picture = *options.picture;
    int x = (point.x - place.left) * size.cx / (place.right - place.left);
    int y = (point.y - place.top) * size.cy / (place.bottom - place.top);
    if (options.fit == images::Fit::Stretch) {
        x = x * picture.width / size.cx;
        y = y * picture.height / size.cy;
    } else if (options.fit == images::Fit::Center) {
        x -= (size.cx - picture.width) / 2;
        y -= (size.cy - picture.height) / 2;
    }
    if (x >= 0 && y >= 0 && x < picture.width && y < picture.height) {
        const std::uint32_t pixel = picture.At(x, y);
        options.transparent = RGB(pixel >> 16 & 0xFF, pixel >> 8 & 0xFF, pixel & 0xFF);
    } else {
        options.transparent = options.fill;
    }
    Choose(hwnd, dialog, options);
}

/// A line of the lists of colors, with the color in front.
void DrawColor(HWND hwnd, const DRAWITEMSTRUCT& draw)
{
    const Palette& colors = Theme::Colors();
    const bool selected = (draw.itemState & ODS_SELECTED) && !(draw.itemState & ODS_COMBOBOXEDIT);
    FillRect(draw.hDC, &draw.rcItem, Theme::Brush(selected ? colors.selection : colors.window));
    std::array<wchar_t, 80> text{};
    if (draw.itemID != static_cast<UINT>(-1) && ComboBox_GetLBTextLen(draw.hwndItem, draw.itemID) < static_cast<int>(text.size())) {
        ComboBox_GetLBText(draw.hwndItem, draw.itemID, text.data());
    }
    RECT line = draw.rcItem;
    const int gap = Scaled(hwnd, 3);
    RECT swatch{line.left + gap, line.top + gap, line.left + line.bottom - line.top + gap, line.bottom - gap};
    if (const std::optional<COLORREF> color = vcl::ParseColor(text.data())) {
        FillRect(draw.hDC, &swatch, Theme::Brush(colors.shadow));
        InflateRect(&swatch, -1, -1);
        const HBRUSH brush = CreateSolidBrush(*color);
        FillRect(draw.hDC, &swatch, brush);
        DeleteObject(brush);
    }
    line.left = swatch.right + 2 * gap;
    SetBkMode(draw.hDC, TRANSPARENT);
    SetTextColor(draw.hDC, draw.itemState & (ODS_DISABLED | ODS_GRAYED) ? colors.grayText : colors.text);
    DrawTextW(draw.hDC, text.data(), -1, &line, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    if (draw.itemState & ODS_FOCUS && !(draw.itemState & ODS_NOFOCUSRECT)) {
        DrawFocusRect(draw.hDC, &draw.rcItem);
    }
}

void DrawPreview(HWND hwnd, const Dialog& dialog, const DRAWITEMSTRUCT& draw)
{
    const Palette& colors = Theme::Colors();
    FillRect(draw.hDC, &draw.rcItem, Theme::Brush(colors.window));
    FrameRect(draw.hDC, &draw.rcItem, Theme::Brush(colors.shadow));
    if (const std::optional<size_t> image = SingleImage(hwnd); image && *image < dialog.strip.Count()) {
        DrawImage(draw.hDC, PreviewArea(hwnd), dialog.strip, *image, 16);
    }
}

// --- Moving images with the mouse ---

/// @param point  In the dialog.
LVINSERTMARK MarkUnder(HWND hwnd, POINT point)
{
    const HWND list = ListOf(hwnd);
    LVINSERTMARK mark{sizeof(mark)};
    mark.iItem = -1;
    MapWindowPoints(hwnd, list, &point, 1);
    RECT client{};
    GetClientRect(list, &client);
    if (PtInRect(&client, point)) {
        ListView_InsertMarkHitTest(list, &point, &mark);
    }
    return mark;
}

void ShowMark(HWND list, LVINSERTMARK mark)
{
    ListView_SetInsertMark(list, &mark);
}

void StopDrag(HWND hwnd, Dialog& dialog)
{
    dialog.dragging = false;
    LVINSERTMARK none{sizeof(none)};
    none.iItem = -1;
    ShowMark(ListOf(hwnd), none);
    if (GetCapture() == hwnd) {
        ReleaseCapture();
    }
}

void Drop(HWND hwnd, Dialog& dialog, POINT point)
{
    const LVINSERTMARK mark = MarkUnder(hwnd, point);
    StopDrag(hwnd, dialog);
    const std::set<size_t> selected = SelectedImages(hwnd);
    if (mark.iItem < 0 || selected.empty()) {
        return;
    }
    // Where they begin among the others.
    const size_t target = static_cast<size_t>(mark.iItem) + (mark.dwFlags & LVIM_AFTER ? 1 : 0);
    const size_t before = static_cast<size_t>(std::distance(selected.begin(), selected.lower_bound(target)));
    const size_t first  = target - before;
    std::vector<size_t> order; // the former places
    for (size_t i = 0; i < dialog.strip.Count(); ++i) {
        if (!selected.contains(i)) {
            order.push_back(i);
        }
    }
    order.insert(order.begin() + static_cast<ptrdiff_t>(first), selected.begin(), selected.end());
    if (std::ranges::is_sorted(order)) {
        return;
    }
    for (size_t to = 0; to < order.size(); ++to) { // what is still behind has moved on by those taken out in front of it
        const size_t from = to + static_cast<size_t>(std::count_if(order.begin() + static_cast<ptrdiff_t>(to), order.end(),
                                                                  [&](size_t other) { return other < order[to]; }));
        dialog.strip.Move(from, to);
    }
    dialog.changed = true;
    std::set<size_t> now;
    for (size_t i = 0; i < selected.size(); ++i) {
        now.insert(first + i);
    }
    ShowImages(hwnd, dialog, now);
}

// --- Messages ---

void OnInit(HWND hwnd, Dialog& dialog)
{
    SetWindowTextW(hwnd, dialog.title.c_str());
    for (const int id : {IDC_IMAGES_TRANSPARENT, IDC_IMAGES_FILL}) {
        const HWND combo = GetDlgItem(hwnd, id);
        ComboBox_AddString(combo, kNone);
        for (const auto& [name, value] : vcl::ColorNames()) {
            if (value <= 0xFFFFFF) { // none of the system
                ComboBox_AddString(combo, name.c_str());
            }
        }
        ComboBox_AddString(combo, kCustom);
    }
    const HWND list = ListOf(hwnd);
    ListView_SetExtendedListViewStyle(list, LVS_EX_DOUBLEBUFFER);
    const int size = ShownSize(hwnd, dialog);
    ListView_SetIconSpacing(list, size + Scaled(hwnd, 20), size + Scaled(hwnd, 28));
    Theme::ApplyToDialog(hwnd);
    ListView_SetInsertMarkColor(list, Theme::Colors().accent);
    ShowImages(hwnd, dialog, dialog.strip.Count() > 0 ? std::set<size_t>{0} : std::set<size_t>());
    SetFocus(dialog.strip.Count() > 0 ? list : GetDlgItem(hwnd, IDC_IMAGES_ADD));
}

void OnCommand(HWND hwnd, Dialog& dialog, int id, int code)
{
    if (dialog.updating) {
        return;
    }
    switch (id) {
    case IDC_IMAGES_ADD:
        Add(hwnd, dialog, false);
        break;
    case IDC_IMAGES_REPLACE:
        Add(hwnd, dialog, true);
        break;
    case IDC_IMAGES_DELETE:
        Delete(hwnd, dialog);
        break;
    case IDC_IMAGES_CLEAR:
        dialog.strip.Clear();
        dialog.changed = true;
        ShowImages(hwnd, dialog, {});
        break;
    case IDC_IMAGES_EXPORT:
        Export(hwnd, dialog);
        break;
    case IDC_IMAGES_TRANSPARENT:
    case IDC_IMAGES_FILL:
        if (code == CBN_SELENDOK) {
            ChooseColor(hwnd, dialog, id);
        }
        break;
    case IDC_IMAGES_FIT:
    case IDC_IMAGES_FIT + 1:
    case IDC_IMAGES_FIT_LAST:
        if (const std::optional<size_t> image = SingleImage(hwnd); image && code == BN_CLICKED) {
            images::Options options = dialog.strip.At(*image);
            options.fit = static_cast<images::Fit>(id - IDC_IMAGES_FIT);
            if (options.fit != dialog.strip.At(*image).fit) {
                Choose(hwnd, dialog, options);
            }
        }
        break;
    case IDC_IMAGES_APPLY:
        Apply(hwnd, dialog);
        break;
    case IDOK:
        if (Apply(hwnd, dialog)) {
            EndDialog(hwnd, IDOK);
        }
        break;
    case IDCANCEL:
        if (dialog.dragging) {
            StopDrag(hwnd, dialog);
        } else {
            EndDialog(hwnd, IDCANCEL);
        }
        break;
    default:
        break;
    }
}

void OnNotify(HWND hwnd, Dialog& dialog, const NMHDR& header)
{
    if (header.idFrom != IDC_IMAGES_LIST || dialog.updating) {
        return;
    }
    if (header.code == LVN_ITEMCHANGED) {
        const auto& change = reinterpret_cast<const NMLISTVIEW&>(header);
        if ((change.uOldState ^ change.uNewState) & LVIS_SELECTED) {
            ShowOptions(hwnd, dialog);
        }
    } else if (header.code == LVN_KEYDOWN) {
        const WORD key = reinterpret_cast<const NMLVKEYDOWN&>(header).wVKey;
        if (key == VK_DELETE) {
            Delete(hwnd, dialog);
        } else if (key == VK_INSERT) {
            Add(hwnd, dialog, false);
        } else if (key == 'A' && GetKeyState(VK_CONTROL) < 0) {
            ListView_SetItemState(header.hwndFrom, -1, LVIS_SELECTED, LVIS_SELECTED);
        }
    } else if (header.code == LVN_BEGINDRAG) {
        dialog.dragging = true;
        SetCapture(hwnd);
    }
}

INT_PTR CALLBACK DialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto* dialog = reinterpret_cast<Dialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    switch (msg) {
    case WM_INITDIALOG:
        SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
        OnInit(hwnd, *reinterpret_cast<Dialog*>(lParam));
        return FALSE; // the focus is set
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        return Theme::ColorText(wParam);
    case WM_DRAWITEM:
        if (dialog && wParam == IDC_IMAGES_PREVIEW) {
            DrawPreview(hwnd, *dialog, *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
        } else {
            DrawColor(hwnd, *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
        }
        return TRUE;
    case WM_NOTIFY:
        if (dialog) {
            OnNotify(hwnd, *dialog, *reinterpret_cast<const NMHDR*>(lParam));
        }
        break;
    case WM_MOUSEMOVE:
        if (dialog && dialog->dragging) {
            const LVINSERTMARK mark = MarkUnder(hwnd, {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
            ShowMark(ListOf(hwnd), mark);
            SetCursor(LoadCursorW(nullptr, mark.iItem >= 0 ? IDC_ARROW : IDC_NO));
        }
        break;
    case WM_LBUTTONDOWN:
        if (const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}; dialog && IsOnPreview(hwnd, point)) {
            try {
                PickTransparent(hwnd, *dialog, point);
            } catch (const xml::Error& error) {
                Complain(hwnd, error.Message());
            }
        }
        break;
    case WM_LBUTTONUP:
        if (dialog && dialog->dragging) {
            Drop(hwnd, *dialog, {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        }
        break;
    case WM_CAPTURECHANGED:
        if (dialog && dialog->dragging) {
            StopDrag(hwnd, *dialog);
        }
        break;
    case WM_SETCURSOR:
        if (POINT point{}; dialog && LOWORD(lParam) == HTCLIENT && GetCursorPos(&point) && ScreenToClient(hwnd, &point) &&
                           IsOnPreview(hwnd, point)) {
            if (const std::optional<size_t> image = SingleImage(hwnd); image && dialog->strip.At(*image).canTransparent) {
                SetCursor(LoadCursorW(nullptr, IDC_CROSS));
                SetWindowLongPtrW(hwnd, DWLP_MSGRESULT, TRUE);
                return TRUE;
            }
        }
        break;
    case WM_COMMAND:
        if (dialog) {
            try {
                OnCommand(hwnd, *dialog, LOWORD(wParam), HIWORD(wParam));
            } catch (const xml::Error& error) {
                Complain(hwnd, error.Message());
            }
            return TRUE;
        }
        break;
    default:
        break;
    }
    return FALSE;
}

} // namespace

void EditImages(HWND owner, const std::wstring& title, images::Strip strip, const std::function<bool(const images::Strip&)>& apply)
{
    Dialog dialog{title, std::move(strip), apply};
    DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_IMAGES), owner, DialogProc, reinterpret_cast<LPARAM>(&dialog));
}

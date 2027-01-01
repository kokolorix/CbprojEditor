#include "ToolIcon.h"

#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <cstdint>
#include <cwctype>
#include <iterator>
#include <span>

#pragma comment(lib, "shell32.lib")

namespace {

/// A bitmap with 32 bits per pixel to draw on, which is empty at first.
class Canvas {
public:
    explicit Canvas(int size) : count_(static_cast<size_t>(size) * static_cast<size_t>(size))
    {
        BITMAPINFO info{{sizeof(BITMAPINFOHEADER), size, -size, 1, 32, BI_RGB}};
        void* bits = nullptr;
        bitmap_ = CreateDIBSection(dc_, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        pixels_ = static_cast<uint32_t*>(bits);
        before_ = SelectObject(dc_, bitmap_);
    }
    ~Canvas()
    {
        Close();
        DeleteObject(bitmap_);
    }
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    HDC Dc() const { return dc_; }
    std::span<uint32_t> Pixels() const { return {pixels_, pixels_ ? count_ : 0}; }
    /// After the last drawing, for the use of the bitmap.
    HBITMAP Close()
    {
        if (dc_) {
            SelectObject(dc_, before_);
            DeleteDC(dc_);
            dc_ = nullptr;
        }
        return bitmap_;
    }

private:
    HDC dc_ = CreateCompatibleDC(nullptr);
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ before_ = nullptr;
    uint32_t* pixels_ = nullptr;
    size_t count_;
};

/// In the given size. An old icon without an alpha channel gets one from its mask, as it would be invisible in a menu.
///
/// @param icon  Is destroyed.
HICON Prepared(HICON icon, int size)
{
    Canvas color(size);
    DrawIconEx(color.Dc(), 0, 0, icon, size, size, 0, nullptr, DI_NORMAL);
    GdiFlush();
    if (std::ranges::any_of(color.Pixels(), [](uint32_t pixel) { return pixel >> 24 != 0; })) {
        const auto scaled = static_cast<HICON>(CopyImage(icon, IMAGE_ICON, size, size, 0));
        DestroyIcon(icon);
        return scaled;
    }
    Canvas mask(size);
    DrawIconEx(mask.Dc(), 0, 0, icon, size, size, 0, nullptr, DI_MASK);
    GdiFlush();
    DestroyIcon(icon);
    std::ranges::transform(color.Pixels(), mask.Pixels(), color.Pixels().begin(), [](uint32_t pixel, uint32_t outside) {
        return (outside & 0xFFFFFF) != 0 ? 0 : pixel | 0xFF000000;
    });
    ICONINFO info{};
    info.fIcon    = TRUE;
    info.hbmColor = color.Close();
    info.hbmMask  = CreateBitmap(size, size, 1, 1, nullptr); // does not count next to an alpha channel
    const HICON result = CreateIconIndirect(&info);
    DeleteObject(info.hbmMask);
    return result;
}

HICON Load(const IconPlace& place, int size)
{
    if (place.file.empty() || place.file.size() >= MAX_PATH) {
        return nullptr;
    }
    wchar_t file[MAX_PATH]{};
    place.file.copy(file, std::size(file) - 1);
    HICON icon = nullptr;
    PrivateExtractIconsW(file, place.index, size, size, &icon, nullptr, 1, 0);
    if (!icon) { // a document, or a program without icons
        SHFILEINFOW info{};
        const UINT which = size > GetSystemMetrics(SM_CXSMICON) ? SHGFI_LARGEICON : SHGFI_SMALLICON;
        if (SHGetFileInfoW(file, 0, &info, sizeof(info), SHGFI_ICON | which)) {
            icon = info.hIcon;
        }
    }
    return icon ? Prepared(icon, size) : nullptr;
}

} // namespace

IconPlace IconPlace::FromText(const std::wstring& text)
{
    IconPlace place{text};
    const size_t comma = text.rfind(L',');
    if (comma != std::wstring::npos) { // that can also be part of the name
        const std::wstring number = text.substr(comma + 1);
        const size_t digits = number.starts_with(L'-') ? 1 : 0;
        if (number.size() > digits && number.size() < digits + 9 &&
            std::all_of(number.begin() + static_cast<std::ptrdiff_t>(digits), number.end(), iswdigit)) {
            place.file.resize(comma);
            place.index = std::stoi(number);
        }
    }
    if (place.file.size() >= 2 && place.file.front() == L'"' && place.file.back() == L'"') {
        place.file = place.file.substr(1, place.file.size() - 2);
    }
    return place;
}

std::wstring IconPlace::Text() const
{
    return index == 0 ? file : file + L"," + std::to_wstring(index);
}

HICON LoadToolIcon(const std::vector<std::wstring>& places, int size)
{
    for (const std::wstring& place : places) {
        if (const HICON icon = Load(IconPlace::FromText(place), size)) {
            return icon;
        }
    }
    return Prepared(CopyIcon(LoadIconW(nullptr, IDI_APPLICATION)), size);
}

bool ChooseIcon(HWND owner, IconPlace& place)
{
    wchar_t file[MAX_PATH]{};
    place.file.copy(file, std::size(file) - 1);
    int index = place.index;
    if (!PickIconDlg(owner, file, std::size(file), &index)) {
        return false;
    }
    place = {file, index};
    return true;
}

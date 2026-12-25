#include "ImageStrip.h"

#include <objidl.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

#include "Project.h"
#include "TextFile.h"
#include "Xml.h"

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "windowscodecs.lib")

using Microsoft::WRL::ComPtr;

namespace images {
namespace {

constexpr int kMaxSize = 16384; ///< Of a picture in each direction.

/// A device context with a bitmap in it.
class Canvas {
public:
    explicit Canvas(HBITMAP bitmap) : dc_(CreateCompatibleDC(nullptr)), bitmap_(bitmap), former_(SelectObject(dc_, bitmap)) {}
    ~Canvas()
    {
        Release();
        DeleteObject(bitmap_);
    }
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    operator HDC() const { return dc_; }
    /// The bitmap, which other functions take only if it is in no device context.
    HBITMAP Release()
    {
        if (dc_) {
            SelectObject(dc_, former_);
            DeleteDC(std::exchange(dc_, nullptr));
        }
        return bitmap_;
    }

private:
    HDC dc_;
    HBITMAP bitmap_;
    HGDIOBJ former_;
};

BITMAPINFO InfoOf(int width, int height)
{
    BITMAPINFO info{};
    info.bmiHeader.biSize        = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth       = width;
    info.bmiHeader.biHeight      = -height; // from the top
    info.bmiHeader.biPlanes      = 1;
    info.bmiHeader.biBitCount    = 32;
    info.bmiHeader.biCompression = BI_RGB;
    return info;
}

HBITMAP MakeBitmap(int width, int height, std::uint32_t*& pixels)
{
    const BITMAPINFO info = InfoOf(width, height);
    void* bits = nullptr;
    const HBITMAP bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap) {
        throw xml::Error(L"There is not enough memory for the picture.");
    }
    pixels = static_cast<std::uint32_t*>(bits);
    return bitmap;
}

HBITMAP MakeScreenBitmap(int width, int height)
{
    const HDC screen = GetDC(nullptr);
    const HBITMAP bitmap = CreateCompatibleBitmap(screen, width, height);
    ReleaseDC(nullptr, screen);
    return bitmap;
}

void Fill(HDC dc, SIZE size, COLORREF color)
{
    const HBRUSH brush = CreateSolidBrush(color);
    const RECT rect{0, 0, size.cx, size.cy};
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
}

/// Of a pixel, without its alpha.
COLORREF ColorOf(std::uint32_t pixel)
{
    return RGB(pixel >> 16 & 0xFF, pixel >> 8 & 0xFF, pixel & 0xFF);
}

/// C++Builder draws a picture with alpha multiplied into the colors and takes it out again, which rounds them.
std::uint32_t Rounded(std::uint32_t pixel)
{
    const int alpha = static_cast<int>(pixel >> 24);
    if (alpha == 0) {
        return 0;
    }
    std::uint32_t result = pixel & 0xFF000000;
    for (const int shift : {0, 8, 16}) {
        const int value = MulDiv(static_cast<int>(pixel >> shift & 0xFF), alpha, 255);
        result |= static_cast<std::uint32_t>(std::min(MulDiv(value, 255, alpha), 255)) << shift;
    }
    return result;
}

template <class T>
bool Get(std::string_view data, size_t at, T& value)
{
    if (at > data.size() || data.size() - at < sizeof(T)) {
        return false;
    }
    std::memcpy(&value, data.data() + at, sizeof(T));
    return true;
}

[[noreturn]] void Unreadable()
{
    throw xml::Error(L"The file is no picture that can be read.");
}

void CheckSize(long long width, long long height)
{
    if (width <= 0 || height <= 0 || width > kMaxSize || height > kMaxSize) {
        Unreadable();
    }
}

/// Windows loads it, for the palettes and the compressed ones. Only 32 bits can have an alpha.
Picture LoadBitmapFile(const std::filesystem::path& file, std::string_view data)
{
    const auto bitmap = static_cast<HBITMAP>(LoadImageW(nullptr, file.c_str(), IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE | LR_CREATEDIBSECTION));
    BITMAP info{};
    if (!bitmap || !GetObjectW(bitmap, sizeof(info), &info)) {
        Unreadable();
    }
    Canvas source(bitmap);
    CheckSize(info.bmWidth, info.bmHeight);
    Picture picture{info.bmWidth, info.bmHeight, {}};
    std::uint32_t* pixels = nullptr;
    const Canvas target(MakeBitmap(picture.width, picture.height, pixels));
    BitBlt(target, 0, 0, picture.width, picture.height, source, 0, 0, SRCCOPY);
    GdiFlush();
    picture.pixels.assign(pixels, pixels + static_cast<size_t>(picture.width) * static_cast<size_t>(picture.height));
    WORD bits = 0;
    if (!Get(data, 28, bits) || bits != 32) {
        for (std::uint32_t& pixel : picture.pixels) {
            pixel &= 0xFFFFFF;
        }
    }
    return picture;
}

/// Of several sizes the wanted one, or the one that is next to that of the icons of Windows, as C++Builder does it.
Picture LoadIconFile(std::string_view data, SIZE wanted)
{
    struct Image {
        BYTE width, height, colors, reserved;
        WORD planes, bits;
        DWORD size, offset;
    };
    WORD count = 0;
    Get(data, 4, count);
    std::optional<Image> best;
    int bestRank = 0;
    for (size_t i = 0; i < count; ++i) {
        Image image{};
        if (!Get(data, 6 + i * sizeof(Image), image) || image.offset > data.size() || data.size() - image.offset < image.size) {
            break;
        }
        const int width  = image.width ? image.width : 256;
        const int height = image.height ? image.height : 256;
        const int rank   = (width == wanted.cx && height == wanted.cy ? 0 : 1000 + std::abs(width - GetSystemMetrics(SM_CXICON))) * 100 - image.bits;
        if (!best || rank < bestRank) {
            best     = image;
            bestRank = rank;
        }
    }
    if (!best) {
        Unreadable();
    }
    Picture picture{best->width ? best->width : 256, best->height ? best->height : 256, {}};
    std::string bytes(data.substr(best->offset, best->size)); // the function takes no constant data
    const HICON icon = CreateIconFromResourceEx(reinterpret_cast<BYTE*>(bytes.data()), best->size, TRUE, 0x00030000, picture.width,
                                                picture.height, LR_DEFAULTCOLOR);
    if (!icon) {
        Unreadable();
    }
    std::uint32_t* pixels = nullptr;
    const Canvas canvas(MakeBitmap(picture.width, picture.height, pixels));
    Fill(canvas, {picture.width, picture.height}, RGB(255, 255, 255));
    DrawIconEx(canvas, 0, 0, icon, 0, 0, 0, nullptr, DI_NORMAL);
    GdiFlush();
    DestroyIcon(icon);
    picture.pixels.assign(pixels, pixels + static_cast<size_t>(picture.width) * static_cast<size_t>(picture.height));
    picture.fixed = true;
    return picture;
}

bool IsTransparent(IWICImagingFactory& factory, IWICBitmapFrameDecode& frame)
{
    WICPixelFormatGUID format{};
    ComPtr<IWICComponentInfo> info;
    ComPtr<IWICPixelFormatInfo2> pixels;
    if (FAILED(frame.GetPixelFormat(&format)) || FAILED(factory.CreateComponentInfo(format, &info)) || FAILED(info.As(&pixels))) {
        return false;
    }
    BOOL transparent = FALSE;
    pixels->SupportsTransparency(&transparent);
    ComPtr<IWICPalette> palette;
    if (!transparent && SUCCEEDED(factory.CreatePalette(&palette)) && SUCCEEDED(frame.CopyPalette(palette.Get()))) {
        palette->HasAlpha(&transparent);
    }
    return transparent;
}

/// PNG, JPEG and GIF.
Picture LoadOther(std::string_view data)
{
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(data.data()), static_cast<UINT>(data.size())));
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapSource> source;
    UINT width  = 0;
    UINT height = 0;
    if (!stream || FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&width, &height)) ||
        FAILED(WICConvertBitmapSource(GUID_WICPixelFormat32bppBGRA, frame.Get(), &source))) {
        Unreadable();
    }
    CheckSize(width, height);
    Picture picture{static_cast<int>(width), static_cast<int>(height), std::vector<std::uint32_t>(static_cast<size_t>(width) * height)};
    if (FAILED(source->CopyPixels(nullptr, width * 4, static_cast<UINT>(picture.pixels.size() * 4),
                                  reinterpret_cast<BYTE*>(picture.pixels.data())))) {
        Unreadable();
    }
    const bool transparent = IsTransparent(*factory.Get(), *frame.Get());
    for (std::uint32_t& pixel : picture.pixels) {
        pixel = transparent ? Rounded(pixel) : pixel & 0xFFFFFF;
    }
    picture.hasCorner = transparent; // without an alpha, C++Builder takes such a picture as it is
    return picture;
}

UINT FlagsOf(const std::wstring& depth)
{
    for (const auto& [name, flags] : {std::pair(L"cdDefault", ILC_COLOR), {L"cd4Bit", ILC_COLOR4}, {L"cd8Bit", ILC_COLOR8},
                                      {L"cd16Bit", ILC_COLOR16}, {L"cd24Bit", ILC_COLOR24}, {L"cd32Bit", ILC_COLOR32}}) {
        if (EqualNoCase(depth, name)) {
            return flags;
        }
    }
    return ILC_COLORDDB;
}

/// White where the bitmap has the color.
HBITMAP MaskOf(const Canvas& image, SIZE size, COLORREF transparent)
{
    const Canvas screen(MakeScreenBitmap(size.cx, size.cy)); // such a one has no alpha that would count
    BitBlt(screen, 0, 0, size.cx, size.cy, image, 0, 0, SRCCOPY);
    Canvas mask(CreateBitmap(size.cx, size.cy, 1, 1, nullptr));
    SetBkColor(screen, transparent);
    BitBlt(mask, 0, 0, size.cx, size.cy, screen, 0, 0, SRCCOPY);
    return static_cast<HBITMAP>(CopyImage(mask.Release(), IMAGE_BITMAP, 0, 0, 0));
}

std::string WriteOnce(HIMAGELIST list, int allocBy)
{
    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(nullptr, 0));
    STATSTG stat{};
    if (!stream || FAILED(ImageList_WriteEx(list, ILP_DOWNLEVEL, stream.Get())) || FAILED(stream->Stat(&stat, STATFLAG_NONAME))) {
        throw xml::Error(L"The images cannot be written.");
    }
    std::string bytes(static_cast<size_t>(stat.cbSize.QuadPart), '\0');
    stream->Seek({}, STREAM_SEEK_SET, nullptr);
    ULONG read = 0;
    stream->Read(bytes.data(), static_cast<ULONG>(bytes.size()), &read);
    if (read != bytes.size() || bytes.size() < 10) {
        throw xml::Error(L"The images cannot be written.");
    }
    const auto grow = static_cast<WORD>(allocBy);
    std::memcpy(bytes.data() + 8, &grow, sizeof(grow)); // Windows rounds it, C++Builder does not
    return bytes;
}

} // namespace

Picture LoadPicture(const std::filesystem::path& file, SIZE wanted)
{
    std::string data;
    if (const std::wstring error = ReadFileBytes(file, data); !error.empty()) {
        throw xml::Error(error);
    }
    using namespace std::string_view_literals;
    if (data.starts_with("BM"sv)) {
        return LoadBitmapFile(file, data);
    }
    return data.starts_with("\0\0\1\0"sv) ? LoadIconFile(data, wanted) : LoadOther(data);
}

std::vector<Picture> Split(const Picture& picture, SIZE size)
{
    std::vector<Picture> parts;
    for (int y = 0; y + size.cy <= picture.height; y += size.cy) {
        for (int x = 0; x + size.cx <= picture.width; x += size.cx) {
            Picture& part = parts.emplace_back(Picture{size.cx, size.cy, {}});
            for (int line = 0; line < size.cy; ++line) {
                const auto begin = picture.pixels.begin() + (static_cast<ptrdiff_t>(y + line) * picture.width + x);
                part.pixels.insert(part.pixels.end(), begin, begin + size.cx);
            }
        }
    }
    return parts;
}

Handle Read(std::string_view binary)
{
    const size_t begin = binary.substr(0, 16).find("IL"); // after a length, if there is one
    if (begin == std::string_view::npos) {
        return nullptr;
    }
    std::string data(binary.substr(begin));
    const auto read = [&data] {
        ComPtr<IStream> stream;
        stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(data.data()), static_cast<UINT>(data.size())));
        return Handle(stream ? ImageList_Read(stream.Get()) : nullptr);
    };
    Handle list = read();
    if (!list && data.size() > 56 && data[18] == 1) { // from an old Windows, which left the color depth out
        data[18] = static_cast<char>(data[18] | data[56]);
        list = read();
    }
    return list;
}

Strip::Strip(std::string_view binary, const Format& format)
    : list_(Read(binary)), size_(format.size), device_(FlagsOf(format.depth) == ILC_COLORDDB),
      alpha_(device_ || FlagsOf(format.depth) == ILC_COLOR32), masked_(format.masked), allocBy_(format.allocBy)
{
    if (!list_ && !binary.empty()) {
        throw xml::Error(L"Windows cannot read these images.");
    }
    if (list_) {
        int width  = 0;
        int height = 0;
        ImageList_GetIconSize(list_.get(), &width, &height);
        size_ = {width, height};
        options_.resize(static_cast<size_t>(ImageList_GetImageCount(list_.get())));
    } else {
        list_.reset(ImageList_Create(size_.cx, size_.cy, FlagsOf(format.depth) | (masked_ ? ILC_MASK : 0), allocBy_, allocBy_));
    }
    if (size_.cx > 256 || size_.cy > 256) {
        throw xml::Error(L"Images of more than 256 pixels cannot be edited.");
    }
    if (!list_) {
        throw xml::Error(L"Windows cannot make images of this size.");
    }
}

void Strip::Insert(size_t index, const std::shared_ptr<const Picture>& picture)
{
    Canvas none(MakeScreenBitmap(size_.cx, size_.cy));
    const HBITMAP empty = none.Release();
    if (ImageList_Add(list_.get(), empty, masked_ ? empty : nullptr) < 0) {
        throw xml::Error(L"Windows cannot add an image.");
    }
    index = std::min(index, options_.size());
    for (int i = ImageList_GetImageCount(list_.get()) - 2; i >= static_cast<int>(index); --i) {
        ImageList_Copy(list_.get(), i, list_.get(), i + 1, ILCF_SWAP);
    }

    Options options{picture};
    if (picture->hasCorner) {
        options.transparent = ColorOf(picture->At(0, picture->height - 1));
    }
    const bool smaller = picture->width < size_.cx || picture->height < size_.cy;
    const bool larger  = picture->width > size_.cx || picture->height > size_.cy;
    if (smaller) {
        options.fill = options.transparent;
    }
    options.fit            = larger ? Fit::Stretch : Fit::Center;
    options.canTransparent = !picture->fixed;
    options.canFill        = !picture->fixed && smaller;
    options.canFit         = !picture->fixed && (smaller || larger);
    options_.insert(options_.begin() + static_cast<ptrdiff_t>(index), std::move(options));
    Draw(index);
}

void Strip::Draw(size_t index)
{
    const Options& options = options_[index];
    const Picture& picture = *options.picture;
    std::uint32_t* pixels = nullptr;
    const Canvas source(MakeBitmap(picture.width, picture.height, pixels));
    std::ranges::copy(picture.pixels, pixels);
    Canvas image(device_ ? MakeScreenBitmap(size_.cx, size_.cy) : MakeBitmap(size_.cx, size_.cy, pixels));
    Fill(image, size_, options.fill.value_or(RGB(0, 0, 0)));
    RECT place{0, 0, picture.width, picture.height};
    if (options.fit == Fit::Stretch) {
        place = {0, 0, size_.cx, size_.cy};
    } else if (options.fit == Fit::Center) {
        OffsetRect(&place, (size_.cx - picture.width) / 2, (size_.cy - picture.height) / 2);
    }
    SetStretchBltMode(image, STRETCH_DELETESCANS);
    StretchBlt(image, place.left, place.top, place.right - place.left, place.bottom - place.top, source, 0, 0, picture.width,
               picture.height, SRCCOPY);
    GdiFlush();
    if (!alpha_) {
        std::for_each_n(pixels, static_cast<size_t>(size_.cx) * static_cast<size_t>(size_.cy), [](std::uint32_t& pixel) { pixel &= 0xFFFFFF; });
    }

    const HIMAGELIST list = list_.get();
    const int at = static_cast<int>(index);
    bool done = false;
    if (!masked_ || !options.transparent) {
        Canvas opaque(CreateBitmap(size_.cx, size_.cy, 1, 1, nullptr));
        PatBlt(opaque, 0, 0, size_.cx, size_.cy, BLACKNESS);
        done = ImageList_Replace(list, at, image.Release(), masked_ ? opaque.Release() : nullptr);
    } else {
        // As C++Builder does it: at the end the list takes the color out, and from there the image is drawn.
        const HBITMAP mask = MaskOf(image, size_, *options.transparent);
        const int last = ImageList_Add(list, image.Release(), mask);
        DeleteObject(mask);
        if (last >= 0) {
            Canvas drawn(MakeScreenBitmap(size_.cx, size_.cy));
            Fill(drawn, size_, RGB(255, 255, 255)); // where new bitmaps of the VCL begin; it shows through a partial alpha
            Canvas drawnMask(CreateBitmap(size_.cx, size_.cy, 1, 1, nullptr));
            PatBlt(drawnMask, 0, 0, size_.cx, size_.cy, WHITENESS); // the list only draws the black into it
            const COLORREF back = ImageList_SetBkColor(list, RGB(255, 255, 255));
            ImageList_Draw(list, last, drawn, 0, 0, ILD_NORMAL);
            ImageList_Draw(list, last, drawnMask, 0, 0, ILD_MASK);
            ImageList_SetBkColor(list, back);
            done = ImageList_Replace(list, at, drawn.Release(), drawnMask.Release());
            ImageList_Remove(list, last);
        }
    }
    if (!done) {
        throw xml::Error(L"Windows cannot change the image.");
    }
}

void Strip::Remove(const std::set<size_t>& indexes)
{
    for (auto it = indexes.rbegin(); it != indexes.rend(); ++it) {
        if (*it < options_.size()) {
            ImageList_Remove(list_.get(), static_cast<int>(*it));
            options_.erase(options_.begin() + static_cast<ptrdiff_t>(*it));
        }
    }
}

void Strip::Clear()
{
    ImageList_RemoveAll(list_.get());
    options_.clear();
}

void Strip::Move(size_t from, size_t to)
{
    while (from != to && from < options_.size() && to < options_.size()) {
        const size_t next = from < to ? from + 1 : from - 1;
        ImageList_Copy(list_.get(), static_cast<int>(next), list_.get(), static_cast<int>(from), ILCF_SWAP);
        std::swap(options_[from], options_[next]);
        from = next;
    }
}

void Strip::Choose(size_t index, const Options& options)
{
    Options& own = options_[index];
    if (own.canTransparent) {
        own.transparent = options.transparent;
    }
    if (own.canFill) {
        own.fill = options.fill;
    }
    if (own.canFit) {
        own.fit = options.fit;
    }
    if (own.picture) {
        Draw(index);
    }
}

std::vector<std::uint32_t> Strip::Pixels(bool masks) const
{
    std::vector<std::uint32_t> result;
    IMAGEINFO info{};
    BITMAP bitmap{};
    if (Count() == 0 || !ImageList_GetImageInfo(list_.get(), 0, &info)) {
        return result;
    }
    const HBITMAP handle = masks ? info.hbmMask : info.hbmImage;
    if (!handle || !GetObjectW(handle, sizeof(bitmap), &bitmap)) {
        return result;
    }
    std::vector<std::uint32_t> all(static_cast<size_t>(bitmap.bmWidth) * static_cast<size_t>(bitmap.bmHeight));
    BITMAPINFO format = InfoOf(bitmap.bmWidth, bitmap.bmHeight);
    const HDC screen = GetDC(nullptr);
    GetDIBits(screen, handle, 0, static_cast<UINT>(bitmap.bmHeight), all.data(), &format, DIB_RGB_COLORS);
    ReleaseDC(nullptr, screen);
    for (size_t i = 0; i < Count(); ++i) {
        ImageList_GetImageInfo(list_.get(), static_cast<int>(i), &info);
        const RECT& place = info.rcImage;
        for (LONG y = place.top; y < place.bottom && y < bitmap.bmHeight; ++y) {
            const auto line = all.begin() + static_cast<ptrdiff_t>(y) * bitmap.bmWidth;
            result.insert(result.end(), line + place.left, line + std::min(place.right, bitmap.bmWidth));
        }
    }
    return result;
}

bool Strip::HasSameImages(const Strip& other) const
{
    return size_.cx == other.size_.cx && size_.cy == other.size_.cy && Count() == other.Count() &&
           Pixels(false) == other.Pixels(false) && Pixels(true) == other.Pixels(true);
}

std::string Strip::Write() const
{
    // C++Builder copies the list twice this way before it writes it, which has an effect on the unused places.
    std::string bytes = WriteOnce(list_.get(), allocBy_);
    for (int i = 0; i < 2; ++i) {
        const images::Handle copy = Read(bytes);
        if (!copy) {
            throw xml::Error(L"The images cannot be written.");
        }
        bytes = WriteOnce(copy.get(), allocBy_);
    }
    return bytes;
}

std::string Strip::Export(const std::set<size_t>& indexes) const
{
    if (indexes.empty()) {
        return {};
    }
    const int columns = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(indexes.size()))));
    const int rows    = (static_cast<int>(indexes.size()) + columns - 1) / columns;
    const SIZE size{columns * size_.cx, rows * size_.cy};
    std::uint32_t* pixels = nullptr;
    const Canvas canvas(MakeBitmap(size.cx, size.cy, pixels));
    Fill(canvas, size, RGB(255, 0, 255));
    int place = 0;
    for (const size_t index : indexes) {
        ImageList_DrawEx(list_.get(), static_cast<int>(index), canvas, place % columns * size_.cx, place / columns * size_.cy, 0, 0,
                         CLR_NONE, CLR_NONE, ILD_TRANSPARENT);
        ++place;
    }
    GdiFlush();

    const DWORD stride = (static_cast<DWORD>(size.cx) * 3 + 3) & ~3u;
    BITMAPINFOHEADER info = InfoOf(size.cx, size.cy).bmiHeader;
    info.biHeight    = size.cy;
    info.biBitCount  = 24;
    info.biSizeImage = stride * static_cast<DWORD>(size.cy);
    BITMAPFILEHEADER file{0x4D42};
    file.bfOffBits = sizeof(file) + sizeof(info);
    file.bfSize    = file.bfOffBits + info.biSizeImage;
    std::string bytes(file.bfSize, '\0');
    std::memcpy(bytes.data(), &file, sizeof(file));
    std::memcpy(bytes.data() + sizeof(file), &info, sizeof(info));
    for (LONG y = 0; y < size.cy; ++y) {
        char* line = bytes.data() + file.bfOffBits + static_cast<size_t>(size.cy - 1 - y) * stride;
        for (LONG x = 0; x < size.cx; ++x) {
            std::memcpy(line + x * 3, &pixels[y * size.cx + x], 3);
        }
    }
    return bytes;
}

} // namespace images

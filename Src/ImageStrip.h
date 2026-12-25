#pragma once

#include <windows.h>
#include <commctrl.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

/// The pictures of a TImageList: reads and writes what the form stores of them, in the same way as the editor of
/// C++Builder, which lets the image list of Windows do the work.
namespace images {

/// A loaded file, or a part of it.
struct Picture {
    int width  = 0;
    int height = 0;
    std::vector<std::uint32_t> pixels; ///< BGRA from the top; the alpha is not multiplied into the colors.
    bool hasCorner = true;             ///< Its color at the bottom left stands for transparent.
    bool fixed     = false;            ///< An icon: nothing about it can be chosen.

    std::uint32_t At(int x, int y) const { return pixels[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)]; }
};

/// BMP, ICO, PNG, JPEG and GIF. Throws xml::Error.
///
/// @param wanted  Of an icon with several sizes, this one is taken if it is there.
Picture LoadPicture(const std::filesystem::path& file, SIZE wanted);
/// The parts of a picture that has several images next to and below each other.
std::vector<Picture> Split(const Picture& picture, SIZE size);

/// How a picture of another size gets into an image; in the order of the dialog.
enum class Fit { Crop, Stretch, Center };

/// What can still be chosen for an image that was added. For all others nothing can.
struct Options {
    std::shared_ptr<const Picture> picture;
    std::optional<COLORREF> transparent;
    std::optional<COLORREF> fill;
    Fit fit = Fit::Crop;
    bool canTransparent = false;
    bool canFill        = false;
    bool canFit         = false;
};

/// What the component says about its images.
struct Format {
    SIZE size{16, 16};
    std::wstring depth = L"cdDeviceDependent"; ///< Its ColorDepth.
    bool masked = true;
    int allocBy = 4;
};

/// Frees a list.
struct Destroy {
    using pointer = HIMAGELIST;
    void operator()(HIMAGELIST list) const { ImageList_Destroy(list); }
};
using Handle = std::unique_ptr<HIMAGELIST, Destroy>;

/// The images that a property Bitmap has; nullptr if it has none that Windows can read.
Handle Read(std::string_view binary);

class Strip {
public:
    /// @param binary  Of the property Bitmap; empty if there is none.
    /// Throws xml::Error.
    Strip(std::string_view binary, const Format& format);

    HIMAGELIST Handle() const { return list_.get(); }
    SIZE Size() const { return size_; }
    size_t Count() const { return options_.size(); }
    const Options& At(size_t index) const { return options_[index]; }

    void Insert(size_t index, const std::shared_ptr<const Picture>& picture);
    void Remove(const std::set<size_t>& indexes);
    void Clear();
    /// @param to  The place it has afterwards.
    void Move(size_t from, size_t to);
    /// Draws an image that was added again. Only what may be chosen changes.
    void Choose(size_t index, const Options& options);

    /// Whether both have the same images, whatever the unused places hold.
    bool HasSameImages(const Strip& other) const;
    /// For the property Bitmap.
    std::string Write() const;
    /// A BMP file with these images next to and below each other, on fuchsia.
    std::string Export(const std::set<size_t>& indexes) const;

private:
    /// The pixels of all images, or of their masks.
    std::vector<std::uint32_t> Pixels(bool masks) const;
    void Draw(size_t index);

    images::Handle list_;
    SIZE size_{};
    bool device_ = true; ///< The bitmaps have the format of the screen.
    bool alpha_  = true;
    bool masked_ = true;
    int allocBy_ = 4;
    std::vector<Options> options_;
};

} // namespace images

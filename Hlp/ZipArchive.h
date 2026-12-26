#pragma once

#include <cstdint>
#include <filesystem>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

/// Reads ZIP archives, taken over from ClipWatch: the list of entries and the content of an entry.
///
/// Entries may be stored or deflated; encrypted ones and other methods are listed, but cannot be
/// read. ZIP64 and data in front of the archive are supported. All functions may be called on any
/// thread.
namespace Zip {

/// An entry of the central directory.
struct Entry {
    std::wstring name;        ///< Path inside the archive, separated by '/'; folders end with '/'.
    uint64_t size = 0;        ///< Unpacked.
    uint64_t packed = 0;
    uint64_t localHeader = 0; ///< Offset in the file.
    uint32_t crc = 0;
    uint16_t method = 0;      ///< 0 is stored, 8 deflated.
    uint16_t dosTime = 0;     ///< Of the last change, in the format of MS-DOS.
    uint16_t dosDate = 0;
    bool encrypted = false;

    bool Directory() const noexcept { return !name.empty() && name.back() == L'/'; }
    bool Readable() const noexcept { return !encrypted && (method == 0 || method == 8); }
};

/// The central directory of an archive.
struct Directory {
    std::vector<Entry> entries;
    uint64_t offset = 0;  ///< Added to the stored offsets: the data in front of the archive.
    std::wstring problem; ///< Why it could not be read, or not completely; empty if it was.
};

/// True for .zip and for formats that are ZIP archives, such as .docx, .jar and .nupkg.
bool HasArchiveExtension(const std::filesystem::path& path);

Directory ReadDirectory(const std::filesystem::path& archive, std::stop_token stop = {});

/// Unpacks an entry and checks it. Returns false and the reason if that fails, or if the entry is
/// larger than the limit.
bool Read(const std::filesystem::path& archive, const Directory& directory, const Entry& entry, uint64_t maxSize,
          std::vector<uint8_t>& data, std::wstring& problem);

/// Unpacks raw deflate data (RFC 1951). The expected size is also the limit. If it returns
/// false, the output has what was unpacked until then.
bool Inflate(std::string_view input, uint64_t expected, std::vector<uint8_t>& output);

uint32_t Crc32(const uint8_t* data, size_t size) noexcept;

/// The entries as a tree. It has all folders, also those that the archive does not list.
struct Tree {
    struct Node {
        std::wstring name;
        std::wstring path;         ///< In the archive; folders end with '/'.
        bool folder = false;
        int entry = -1;            ///< Index into Directory::entries; -1 for a folder that is not listed.
        std::vector<int> children; ///< Indices into nodes: folders first, then by name.
    };
    std::vector<Node> nodes; ///< The first one is the archive itself.

    /// Returns the index of the node, or -1.
    int Find(std::wstring_view path) const;
};

Tree BuildTree(const Directory& directory);

/// Unpacks an entry, or a folder with everything in it, into %TEMP%\CbprojEditor\<process id> and
/// returns its path there. Returns an empty path and the reason if that fails, or if there is more
/// than the limit.
std::filesystem::path ExtractToTemp(const std::filesystem::path& archive, const std::wstring& entry,
                                    uint64_t maxSize, std::stop_token stop, std::wstring& problem);

/// Removes what earlier processes have unpacked. Not at the end of a process: files on the
/// clipboard must still be there when they are pasted.
void RemoveTempFiles();

/// Where ExtractToTemp() puts the files of this process.
std::filesystem::path TempRoot();

} // namespace Zip

#include "TextFile.h"

#include <cwctype>
#include <format>
#include <map>
#include <mutex>
#include <string_view>
#include <utility>

namespace {

constexpr UINT kUtf16Le = 1200;
constexpr UINT kUtf16Be = 1201;
constexpr LONGLONG kMaxSize = 64LL * 1024 * 1024;
constexpr size_t kBinarySample = 8000;
constexpr wchar_t kBinary[] = L"This is a binary file.";

class FileHandle {
public:
    explicit FileHandle(HANDLE handle) : handle_(handle) {}
    ~FileHandle()
    {
        if (handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(handle_);
        }
    }
    FileHandle(const FileHandle&) = delete;
    FileHandle& operator=(const FileHandle&) = delete;
    operator HANDLE() const { return handle_; }

private:
    HANDLE handle_;
};

std::wstring SystemMessage(DWORD error)
{
    wchar_t buffer[512]{};
    DWORD length = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, error, 0,
                                  buffer, ARRAYSIZE(buffer), nullptr);
    while (length > 0 && std::iswspace(buffer[length - 1])) {
        --length;
    }
    return length > 0 ? std::wstring(buffer, length) : std::format(L"Error {}", error);
}

std::wstring Decode(std::string_view bytes, UINT codePage)
{
    std::wstring text;
    if (codePage == kUtf16Le || codePage == kUtf16Be) {
        text.reserve(bytes.size() / 2);
        const size_t low = codePage == kUtf16Le ? 0 : 1;
        for (size_t i = 0; i + 1 < bytes.size(); i += 2) {
            text += static_cast<wchar_t>(static_cast<unsigned char>(bytes[i + low]) |
                                         static_cast<unsigned char>(bytes[i + 1 - low]) << 8);
        }
        return text;
    }
    const int length = static_cast<int>(bytes.size());
    text.resize(static_cast<size_t>(MultiByteToWideChar(codePage, 0, bytes.data(), length, nullptr, 0)));
    MultiByteToWideChar(codePage, 0, bytes.data(), length, text.data(), static_cast<int>(text.size()));
    return text;
}

struct LessPath {
    bool operator()(const std::wstring& a, const std::wstring& b) const
    {
        return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    }
};

std::mutex chosenMutex_;
std::map<std::wstring, UINT, LessPath> chosen_; ///< See ChooseCodePage().

std::string_view MarkOf(UINT codePage)
{
    return codePage == CP_UTF8    ? "\xEF\xBB\xBF"
           : codePage == kUtf16Le ? "\xFF\xFE"
           : codePage == kUtf16Be ? "\xFE\xFF"
                                  : "";
}

LineEnds FindLineEnds(std::string_view text)
{
    bool crLf = false;
    bool lf = false;
    bool cr = false;
    for (size_t i = text.find_first_of("\r\n"); i != std::string_view::npos; i = text.find_first_of("\r\n", i + 1)) {
        if (text[i] == '\n') {
            lf = true;
        } else if (i + 1 < text.size() && text[i + 1] == '\n') {
            crLf = true;
            ++i;
        } else {
            cr = true;
        }
    }
    if (crLf + lf + cr > 1) {
        return LineEnds::Mixed;
    }
    return lf ? LineEnds::Lf : cr ? LineEnds::Cr : LineEnds::CrLf;
}

} // namespace

std::wstring ReadFileBytes(const std::filesystem::path& path, std::string& bytes)
{
    // Shares everything, as C++Builder may have the file open.
    const FileHandle file(CreateFileW(path.c_str(), GENERIC_READ,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                      FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    LARGE_INTEGER size{};
    if (file == INVALID_HANDLE_VALUE || !GetFileSizeEx(file, &size)) {
        return SystemMessage(GetLastError());
    }
    if (size.QuadPart > kMaxSize) {
        return std::format(L"The file is too large to be shown ({} MB).", size.QuadPart / (1024 * 1024));
    }
    bytes.resize(static_cast<size_t>(size.QuadPart));
    DWORD read = 0;
    if (!ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr)) {
        return SystemMessage(GetLastError());
    }
    bytes.resize(read);
    return {};
}

std::wstring WriteFileBytes(const std::filesystem::path& path, std::string_view bytes)
{
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY)) {
        return L"The file is read-only.";
    }
    std::filesystem::path temporary = path;
    temporary += std::format(L".{}.tmp", GetCurrentProcessId());
    DWORD error = ERROR_SUCCESS;
    {
        const FileHandle file(CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                          FILE_ATTRIBUTE_NORMAL, nullptr));
        if (file == INVALID_HANDLE_VALUE) {
            return SystemMessage(GetLastError());
        }
        DWORD written = 0;
        if (!WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) ||
            !FlushFileBuffers(file)) {
            error = GetLastError();
        } else if (written != bytes.size()) {
            error = ERROR_DISK_FULL;
        }
    }
    // Keeps the attributes and the access rights of the file.
    if (error == ERROR_SUCCESS && !(attributes == INVALID_FILE_ATTRIBUTES
                                        ? MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH)
                                        : ReplaceFileW(path.c_str(), temporary.c_str(), nullptr,
                                                       REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr))) {
        error = GetLastError();
    }
    if (error != ERROR_SUCCESS) {
        DeleteFileW(temporary.c_str());
        return SystemMessage(error);
    }
    return {};
}

bool IsUtf8(std::string_view bytes)
{
    return bytes.empty() || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(),
                                                static_cast<int>(bytes.size()), nullptr, 0) > 0;
}

std::string ToUtf8(std::wstring_view text)
{
    const int length = static_cast<int>(text.size());
    std::string result(static_cast<size_t>(WideCharToMultiByte(CP_UTF8, 0, text.data(), length, nullptr, 0, nullptr,
                                                               nullptr)),
                       '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), length, result.data(), static_cast<int>(result.size()), nullptr,
                        nullptr);
    return result;
}

std::wstring FromUtf8(std::string_view text)
{
    return Decode(text, CP_UTF8);
}

void ChooseCodePage(const std::filesystem::path& file, std::optional<UINT> codePage)
{
    const std::scoped_lock lock(chosenMutex_);
    if (codePage) {
        chosen_[file.native()] = *codePage;
    } else {
        chosen_.erase(file.native());
    }
}

std::optional<UINT> ChosenCodePage(const std::filesystem::path& file)
{
    const std::scoped_lock lock(chosenMutex_);
    const auto it = chosen_.find(file.native());
    return it != chosen_.end() ? std::optional(it->second) : std::nullopt;
}

TextFile ReadTextFile(const std::filesystem::path& path)
{
    TextFile file;
    std::string bytes;
    file.error = ReadFileBytes(path, bytes);
    return file.error.empty() ? DecodeTextFile(path, std::move(bytes)) : file;
}

TextFile DecodeTextFile(const std::filesystem::path& path, std::string bytes)
{
    const std::optional<UINT> codePage = ChosenCodePage(path);
    TextFile file = codePage ? DecodeTextFile(std::move(bytes), *codePage) : DecodeTextFile(std::move(bytes));
    file.chosen   = codePage.has_value();
    return file;
}

TextFile DecodeTextFile(std::string bytes)
{
    for (const UINT codePage : {UINT{CP_UTF8}, kUtf16Le, kUtf16Be}) {
        if (bytes.starts_with(MarkOf(codePage))) {
            return DecodeTextFile(std::move(bytes), codePage);
        }
    }
    if (std::string_view(bytes).substr(0, kBinarySample).find('\0') != std::string_view::npos) {
        TextFile file;
        file.error = kBinary; // found out without decoding all of it
        return file;
    }
    const UINT codePage = IsUtf8(bytes) ? CP_UTF8 : GetACP();
    return DecodeTextFile(std::move(bytes), codePage);
}

TextFile DecodeTextFile(std::string bytes, UINT codePage)
{
    TextFile file;
    file.codePage = codePage;
    const std::string_view mark = MarkOf(codePage);
    file.byteOrderMark = !mark.empty() && bytes.starts_with(mark);
    if (file.byteOrderMark) {
        bytes.erase(0, mark.size());
    }

    // After a byte order mark the bytes stay as they are, even if some of them are invalid.
    const bool same = codePage == CP_UTF8 && (file.byteOrderMark || IsUtf8(bytes));
    file.text = same ? std::move(bytes) : ToUtf8(Decode(bytes, codePage));
    if (file.text.find('\0') != std::string::npos) {
        file.text.clear();
        file.error = kBinary;
        return file;
    }
    file.lineEnds = FindLineEnds(file.text);
    return file;
}

std::string EncodeTextFile(std::string_view text, const TextFile& file)
{
    if (file.codePage == CP_UTF8) {
        return (file.byteOrderMark ? "\xEF\xBB\xBF" : "") + std::string(text);
    }
    std::wstring wide = Decode(text, CP_UTF8);
    std::string bytes;
    if (file.codePage == kUtf16Le || file.codePage == kUtf16Be) {
        if (file.byteOrderMark) {
            wide.insert(0, 1, L'\xFEFF');
        }
        bytes.reserve(wide.size() * 2);
        for (const wchar_t c : wide) {
            const char low  = static_cast<char>(c & 0xFF);
            const char high = static_cast<char>(c >> 8);
            bytes += file.codePage == kUtf16Le ? low : high;
            bytes += file.codePage == kUtf16Le ? high : low;
        }
        return bytes;
    }
    const int length = static_cast<int>(wide.size());
    bytes.resize(static_cast<size_t>(WideCharToMultiByte(file.codePage, WC_NO_BEST_FIT_CHARS, wide.data(), length,
                                                         nullptr, 0, nullptr, nullptr)));
    WideCharToMultiByte(file.codePage, WC_NO_BEST_FIT_CHARS, wide.data(), length, bytes.data(),
                        static_cast<int>(bytes.size()), nullptr, nullptr);
    return bytes;
}

std::string Encodable(std::string_view text, UINT codePage)
{
    if (codePage == CP_UTF8 || codePage == kUtf16Le || codePage == kUtf16Be) {
        return std::string(text);
    }
    TextFile file;
    file.codePage = codePage;
    return ToUtf8(Decode(EncodeTextFile(text, file), codePage));
}

std::wstring EncodingName(const TextFile& file)
{
    switch (file.codePage) {
    case CP_UTF8:
        return file.byteOrderMark ? L"UTF-8 with BOM" : L"UTF-8";
    case kUtf16Le:
        return L"UTF-16 LE";
    case kUtf16Be:
        return L"UTF-16 BE";
    default:
        return std::format(L"ANSI ({})", file.codePage);
    }
}

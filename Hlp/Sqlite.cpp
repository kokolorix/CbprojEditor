#include "Sqlite.h"

#include <windows.h>

#include <utility>

#include "TextFile.h"

namespace sqlite {

namespace {

// From sqlite3.h, whose place in the Windows SDK depends on its version.
constexpr int kOk           = 0;
constexpr int kBusy         = 5;
constexpr int kLocked       = 6;
constexpr int kRow          = 100;
constexpr int kDone         = 101;
constexpr int kNull         = 5;
constexpr int kOpenReadOnly = 1;

constexpr int kAttempts   = 50; // while another program is writing
constexpr DWORD kInterval = 100; // ms

/// Windows has the library since the first version of Windows 10.
struct Library {
    HMODULE module = LoadLibraryExW(L"winsqlite3.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);

    int(WINAPI* open)(const char*, void**, int, const char*)                = Find<decltype(open)>("sqlite3_open_v2");
    int(WINAPI* close)(void*)                                               = Find<decltype(close)>("sqlite3_close");
    const char*(WINAPI* message)(void*)                                     = Find<decltype(message)>("sqlite3_errmsg");
    int(WINAPI* prepare)(void*, const char*, int, void**, const char**)     = Find<decltype(prepare)>("sqlite3_prepare_v2");
    int(WINAPI* step)(void*)                                                = Find<decltype(step)>("sqlite3_step");
    int(WINAPI* finalize)(void*)                                            = Find<decltype(finalize)>("sqlite3_finalize");
    int(WINAPI* type)(void*, int)                                           = Find<decltype(type)>("sqlite3_column_type");
    const void*(WINAPI* blob)(void*, int)                                   = Find<decltype(blob)>("sqlite3_column_blob");
    int(WINAPI* bytes)(void*, int)                                          = Find<decltype(bytes)>("sqlite3_column_bytes");
    int64_t(WINAPI* number)(void*, int)                                     = Find<decltype(number)>("sqlite3_column_int64");

    bool Complete() const
    {
        return open && close && message && prepare && step && finalize && type && blob && bytes && number;
    }

private:
    template <typename F>
    F Find(const char* name) const
    {
        return module ? reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(module, name))) : nullptr;
    }
};

const Library& Get()
{
    static const Library library;
    return library;
}

/// Tries again as long as another program is writing.
template <typename F>
int Patiently(const std::stop_token& stop, const F& call)
{
    int result = call();
    for (int i = 0; i < kAttempts && ((result & 0xFF) == kBusy || (result & 0xFF) == kLocked) && !stop.stop_requested(); ++i) {
        Sleep(kInterval);
        result = call();
    }
    return result;
}

} // namespace

Database::Database(const std::filesystem::path& file, std::stop_token stop) : stop_(std::move(stop))
{
    const Library& library = Get();
    if (!library.Complete()) {
        throw Error(L"This version of Windows has no winsqlite3.dll");
    }
    if (library.open(ToUtf8(file.native()).c_str(), &handle_, kOpenReadOnly, nullptr) != kOk) {
        const std::wstring message = handle_ ? FromUtf8(library.message(handle_)) : std::wstring(L"Out of memory");
        library.close(handle_);
        throw Error(message);
    }
}

Database::~Database()
{
    Get().close(handle_);
}

Statement::Statement(Database& database, const char* sql) : database_(database)
{
    if (Patiently(database.stop_, [&] { return Get().prepare(database.handle_, sql, -1, &handle_, nullptr); }) != kOk) {
        throw Error(FromUtf8(Get().message(database.handle_)));
    }
}

Statement::~Statement()
{
    Get().finalize(handle_);
}

/// Only the first step can meet another program: from then on this one has its lock.
bool Statement::Next()
{
    const int result = Patiently(database_.stop_, [this] { return Get().step(handle_); });
    if (result != kRow && result != kDone) {
        throw Error(FromUtf8(Get().message(database_.handle_)));
    }
    return result == kRow;
}

std::string_view Statement::Text(int column) const
{
    const auto* data = static_cast<const char*>(Get().blob(handle_, column)); // before the size, as the manual asks for
    const int size   = Get().bytes(handle_, column);
    return data ? std::string_view(data, static_cast<size_t>(size)) : std::string_view();
}

int64_t Statement::Number(int column) const
{
    return Get().number(handle_, column);
}

bool Statement::Null(int column) const
{
    return Get().type(handle_, column) == kNull;
}

} // namespace sqlite

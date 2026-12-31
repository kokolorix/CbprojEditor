#pragma once

#include <cstdint>
#include <filesystem>
#include <stop_token>
#include <string>
#include <string_view>

/// Reads SQLite databases with the library that is part of Windows (winsqlite3.dll). Nothing is ever written.
namespace sqlite {

/// Why something failed, for the user.
class Error {
public:
    explicit Error(std::wstring message) : message_(std::move(message)) {}
    const std::wstring& Message() const { return message_; }

private:
    std::wstring message_;
};

class Database {
public:
    /// Throws Error. While another program is writing, each step waits for it for some seconds, but not after a stop.
    Database(const std::filesystem::path& file, std::stop_token stop);
    ~Database();
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

private:
    friend class Statement;
    void* handle_ = nullptr;
    std::stop_token stop_;
};

class Statement {
public:
    /// Throws Error, also if the database has no such table or column.
    Statement(Database& database, const char* sql);
    ~Statement();
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;

    /// Goes to the next row, at first to the first one. Returns false after the last one. Throws Error.
    bool Next();

    // The columns of the row, from 0. A text is valid until the next row; NULL is an empty one, or 0.
    std::string_view Text(int column) const;
    int64_t Number(int column) const;
    bool Null(int column) const;

private:
    Database& database_;
    void* handle_ = nullptr;
};

} // namespace sqlite

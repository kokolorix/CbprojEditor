#include "DialogText.h"

#include <algorithm>

std::wstring TrimmedText(HWND control)
{
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(control)), L'\0');
    GetWindowTextW(control, text.data(), static_cast<int>(text.size()) + 1);
    const size_t first = text.find_first_not_of(L' ');
    return first == std::wstring::npos ? std::wstring() : text.substr(first, text.find_last_not_of(L' ') - first + 1);
}

bool IsIdentifier(const std::wstring& text)
{
    const auto letter = [](wchar_t c) { return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || c == L'_'; };
    return !text.empty() && text.size() <= 100 && letter(text.front()) &&
           std::ranges::all_of(text, [&letter](wchar_t c) { return letter(c) || (c >= L'0' && c <= L'9'); });
}

bool IsFileName(const std::wstring& name)
{
    return !name.empty() && name.find_first_of(L"\\/:*?\"<>|$%") == std::wstring::npos && name.back() != L'.';
}

bool IsFormClass(const std::wstring& name)
{
    return IsIdentifier(name) && name.front() == L'T' && IsIdentifier(name.substr(1));
}

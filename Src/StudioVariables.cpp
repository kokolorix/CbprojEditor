#include "StudioVariables.h"

#include <windows.h>

#include <algorithm>
#include <mutex>
#include <utility>

#include "BdsLib.h"

#pragma comment(lib, "advapi32.lib")

namespace studio {
namespace {

constexpr wchar_t kVariables[] = L"Environment Variables";
constexpr wchar_t kVariablesX64[] = L"Environment Variables x64"; // has a few of its own

std::wstring ErrorText(DWORD error)
{
    wchar_t text[512]{};
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, error, 0, text, ARRAYSIZE(text), nullptr);
    return text;
}

std::mutex mutex_;
std::shared_ptr<const Variables> present_; ///< Empty until the first use.

/// Without the root key; empty if the version of C++Builder is unknown.
std::wstring KeyPath(const wchar_t* name)
{
    const std::wstring version = BdsLibFolder().parent_path().filename().wstring();
    if (version.empty() || version.front() < L'0' || version.front() > L'9') {
        return {};
    }
    return L"Software\\Embarcadero\\BDS\\" + version + L'\\' + name;
}

Variables Read()
{
    Variables variables;
    const std::wstring path = KeyPath(kVariables);
    HKEY key = nullptr;
    if (path.empty() || RegOpenKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return variables;
    }
    std::wstring name(16384, L'\0'); // the longest name of a value
    std::wstring value(1024, L'\0');
    for (DWORD i = 0;;) {
        auto length = static_cast<DWORD>(name.size());
        auto size   = static_cast<DWORD>((value.size() - 1) * sizeof(wchar_t));
        DWORD type  = 0;
        const LSTATUS status =
            RegEnumValueW(key, i, name.data(), &length, nullptr, &type, reinterpret_cast<BYTE*>(value.data()), &size);
        if (status == ERROR_MORE_DATA) {
            value.resize(std::max<size_t>(value.size() * 2, size / sizeof(wchar_t) + 2));
            continue;
        }
        if (status != ERROR_SUCCESS) {
            break;
        }
        if (length > 0 && (type == REG_SZ || type == REG_EXPAND_SZ)) {
            const std::wstring_view text(value.data(), size / sizeof(wchar_t));
            variables.emplace(name.substr(0, length), text.substr(0, text.find(L'\0')));
        }
        ++i;
    }
    RegCloseKey(key);
    return variables;
}

/// @param open  The variables whose values are being resolved.
std::wstring Resolve(const Variables& variables, const std::wstring& text, std::vector<std::wstring>& open)
{
    std::wstring result;
    size_t position = 0;
    for (;;) {
        const size_t begin = text.find(L"$(", position);
        const size_t end   = begin == std::wstring::npos ? begin : text.find(L')', begin);
        if (end == std::wstring::npos) {
            return result + text.substr(position);
        }
        const std::wstring name = text.substr(begin + 2, end - begin - 2);
        result += text.substr(position, begin - position);
        const auto variable = variables.find(name);
        const LessNoCase less;
        if (variable == variables.end() ||
            std::ranges::any_of(open, [&](const std::wstring& other) { return !less(other, name) && !less(name, other); })) {
            result += EnvironmentVariable(name.c_str());
        } else {
            open.push_back(name);
            result += Resolve(variables, variable->second, open);
            open.pop_back();
        }
        position = end + 1;
    }
}

std::wstring ValueIn(const Variables& variables, const std::wstring& name)
{
    std::vector<std::wstring> open;
    return Resolve(variables, L"$(" + name + L")", open);
}

} // namespace

bool LessNoCase::operator()(const std::wstring& a, const std::wstring& b) const
{
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
}

std::shared_ptr<const Variables> Present()
{
    const std::scoped_lock lock(mutex_);
    if (!present_) {
        present_ = std::make_shared<const Variables>(Read());
    }
    return present_;
}

std::vector<std::wstring> Reload()
{
    const std::shared_ptr<const Variables> before = Present();
    const auto now = std::make_shared<const Variables>(Read());
    std::vector<std::wstring> changed;
    if (*now == *before) {
        return changed;
    }
    {
        const std::scoped_lock lock(mutex_);
        present_ = now;
    }
    Variables all = *before;
    all.insert(now->begin(), now->end());
    for (const auto& [name, value] : all) {
        const auto old     = before->find(name);
        const auto current = now->find(name);
        const bool same = (old == before->end()) == (current == now->end()) &&
                          (old == before->end() || old->second == current->second);
        if (!same || ValueIn(*before, name) != ValueIn(*now, name)) {
            changed.push_back(name);
        }
    }
    return changed;
}

std::wstring Resolve(const std::wstring& text)
{
    std::vector<std::wstring> open;
    return Resolve(*Present(), text, open);
}

std::wstring Resolve(const std::wstring& text, const Variables& variables)
{
    std::vector<std::wstring> open;
    return Resolve(variables, text, open);
}

std::wstring ValueOf(const std::wstring& name)
{
    return ValueIn(*Present(), name);
}

std::wstring Write(const std::wstring& name, const std::wstring& value)
{
    const std::wstring path = KeyPath(kVariables);
    if (path.empty()) {
        return L"The version of C++Builder is unknown.";
    }
    const auto set = [&](HKEY key) {
        return RegSetValueExW(key, name.c_str(), 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                              static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    };
    HKEY key = nullptr;
    LSTATUS status = RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr);
    if (status == ERROR_SUCCESS) {
        status = set(key);
        RegCloseKey(key);
    }
    // Only where it is already, so that both have the same.
    if (status == ERROR_SUCCESS && RegOpenKeyExW(HKEY_CURRENT_USER, KeyPath(kVariablesX64).c_str(), 0,
                                                 KEY_QUERY_VALUE | KEY_SET_VALUE, &key) == ERROR_SUCCESS) {
        if (RegQueryValueExW(key, name.c_str(), nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS) {
            status = set(key);
        }
        RegCloseKey(key);
    }
    return status == ERROR_SUCCESS ? std::wstring()
                                   : L"HKEY_CURRENT_USER\\" + path + L"\n\n" + ErrorText(static_cast<DWORD>(status));
}

std::wstring SingleMacro(std::wstring_view text)
{
    const auto strip = [&text](const wchar_t* characters) {
        const size_t first = text.find_first_not_of(characters);
        text = first == text.npos ? std::wstring_view() : text.substr(first, text.find_last_not_of(characters) - first + 1);
    };
    strip(L" \t\r\n");
    strip(L"\"");
    if (!text.starts_with(L"$(") || text.find(L')') != text.size() - 1 || text.size() < 4) {
        return {};
    }
    return std::wstring(text.substr(2, text.size() - 3));
}

} // namespace studio

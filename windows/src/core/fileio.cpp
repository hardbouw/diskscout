#include "core/fileio.h"

#include <algorithm>

#include "core/paths.h"

namespace ds {
namespace {

constexpr long long kUnixEpochTicks = 116444736000000000LL;  // 1970-01-01 in 100 ns ticks since 1601

std::wstring environmentVariable(const wchar_t* name) {
    DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0) return L"";
    std::wstring value(needed, L'\0');
    DWORD written = GetEnvironmentVariableW(name, &value[0], needed);
    if (written == 0 || written >= needed) return L"";
    value.resize(written);
    return value;
}

}  // namespace

bool readFile(const std::wstring& path, std::string& contents) {
    HANDLE file = CreateFileW(extendedPath(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(file, &size) && size.QuadPart < 512LL * 1024 * 1024;
    if (ok) {
        contents.resize(static_cast<size_t>(size.QuadPart));
        DWORD total = 0;
        while (ok && total < contents.size()) {
            DWORD read = 0;
            ok = ReadFile(file, &contents[total], static_cast<DWORD>(contents.size() - total), &read, nullptr) && read > 0;
            total += read;
        }
        contents.resize(total);
    }
    DWORD error = GetLastError();
    CloseHandle(file);
    SetLastError(error);
    return ok;
}

bool writeFileAtomically(const std::wstring& path, const std::string& contents) {
    std::wstring temporary = path + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    HANDLE file = CreateFileW(extendedPath(temporary).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    bool ok = true;
    size_t total = 0;
    while (ok && total < contents.size()) {
        DWORD chunk = static_cast<DWORD>(std::min<size_t>(contents.size() - total, 1 << 24));
        DWORD written = 0;
        ok = WriteFile(file, contents.data() + total, chunk, &written, nullptr) && written == chunk;
        total += written;
    }
    ok = ok && FlushFileBuffers(file);
    DWORD error = GetLastError();
    CloseHandle(file);
    if (ok) ok = MoveFileExW(extendedPath(temporary).c_str(), extendedPath(path).c_str(),
                             MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    if (!ok) {
        error = GetLastError();
        DeleteFileW(extendedPath(temporary).c_str());
    }
    SetLastError(error);
    return ok;
}

std::wstring dataFolder() {
    std::wstring local = environmentVariable(L"LOCALAPPDATA");
    if (local.empty()) local = joinPath(joinPath(homeFolder(), L"AppData"), L"Local");
    return joinPath(local, L"DiskScout");
}

bool ensureDataFolder() {
    std::wstring folder = dataFolder();
    return CreateDirectoryW(extendedPath(folder).c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
}

std::wstring homeFolder() {
    std::wstring home = environmentVariable(L"USERPROFILE");
    if (home.empty()) {
        home = environmentVariable(L"HOMEDRIVE") + environmentVariable(L"HOMEPATH");
    }
    std::wstring normalized;
    if (normalizePath(home, normalized)) return normalized;
    return home;
}

double unixNow() {
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    long long ticks = (static_cast<long long>(now.dwHighDateTime) << 32) | now.dwLowDateTime;
    return fileTimeToUnix(ticks);
}

double fileTimeToUnix(long long ticks) {
    return static_cast<double>(ticks - kUnixEpochTicks) / 10000000.0;
}

std::wstring errorMessage(DWORD code) {
    wchar_t* buffer = nullptr;
    DWORD length = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
        FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0, reinterpret_cast<wchar_t*>(&buffer), 0, nullptr);
    std::wstring message;
    if (length && buffer) {
        message.assign(buffer, length);
        LocalFree(buffer);
    }
    while (!message.empty() && (message.back() == L'\n' || message.back() == L'\r' || message.back() == L' ')) {
        message.pop_back();
    }
    if (message.empty()) message = L"Error " + std::to_wstring(code);
    return message;
}

std::string toUtf8(const std::wstring& text) {
    if (text.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), &result[0], needed, nullptr, nullptr);
    return result;
}

std::wstring fromUtf8(const std::string& text) {
    if (text.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring result(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), &result[0], needed);
    return result;
}

}  // namespace ds

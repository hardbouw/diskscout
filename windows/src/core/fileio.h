// Small file helpers: whole-file reads, atomic writes, the app's data folder, the time.
#pragma once

#include <windows.h>

#include <string>

namespace ds {

// Reads a whole file. Returns false (with GetLastError set) when it can't.
bool readFile(const std::wstring& path, std::string& contents);

// Writes `contents` to a temporary file next to `path`, then renames it over `path`, so a
// reader never sees half a file. The temporary name includes the process ID, so the web
// version (which uses sizes.tmp) and this app never write the same temporary file.
bool writeFileAtomically(const std::wstring& path, const std::string& contents);

// %LOCALAPPDATA%\DiskScout, as app.py computes it. Created on demand by ensureDataFolder().
std::wstring dataFolder();
bool ensureDataFolder();

// The user's home folder: %USERPROFILE%, which Python's Path.home() also uses, so the
// remembered sizes of Home have the same keys in both apps.
std::wstring homeFolder();

// Seconds since 1970-01-01 UTC, like Python's time.time().
double unixNow();
// A FILETIME (100 ns ticks since 1601) as seconds since 1970.
double fileTimeToUnix(long long ticks);

// Windows' own message for an error code, without the trailing newline.
std::wstring errorMessage(DWORD code);

// UTF-16 <-> UTF-8, for console output and files.
std::string toUtf8(const std::wstring& text);
std::wstring fromUtf8(const std::string& text);

}  // namespace ds

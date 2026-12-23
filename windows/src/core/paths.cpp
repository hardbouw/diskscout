#include "core/paths.h"

#include <windows.h>

#include <cwctype>

namespace ds {
namespace {

bool isSeparator(wchar_t c) { return c == L'\\' || c == L'/'; }

// ntpath.splitdrive: "C:" or "\\server\share" (only the forms Disk Scout meets).
size_t driveLength(const std::wstring& p) {
    if (p.size() >= 2 && isSeparator(p[0]) && isSeparator(p[1]) && !(p.size() > 2 && isSeparator(p[2]))) {
        // UNC: \\server\share
        size_t server = p.find_first_of(L"\\/", 2);
        if (server == std::wstring::npos) return p.size();
        size_t share = p.find_first_of(L"\\/", server + 1);
        return share == std::wstring::npos ? p.size() : share;
    }
    if (p.size() >= 2 && p[1] == L':') return 2;
    return 0;
}

// ntpath.split, returning (head, tail).
void ntSplit(const std::wstring& p, std::wstring& head, std::wstring& tail) {
    size_t drive = driveLength(p);
    std::wstring rest = p.substr(drive);
    size_t i = rest.size();
    while (i > 0 && !isSeparator(rest[i - 1])) --i;
    std::wstring h = rest.substr(0, i);
    tail = rest.substr(i);
    // Strip trailing separators from head, unless it's all separators.
    size_t end = h.size();
    while (end > 0 && isSeparator(h[end - 1])) --end;
    if (end > 0) h.resize(end);
    head = p.substr(0, drive) + h;
}

}  // namespace

std::wstring directoryName(const std::wstring& path) {
    std::wstring head, tail;
    ntSplit(path, head, tail);
    return head;
}

std::wstring baseName(const std::wstring& path) {
    std::wstring head, tail;
    ntSplit(path, head, tail);
    return tail;
}

bool isRoot(const std::wstring& path) { return directoryName(path) == path; }

SplitPath splitPath(const std::wstring& path) {
    if (isRoot(path)) return {L"", path};
    std::wstring head, tail;
    ntSplit(path, head, tail);
    return {head, tail};
}

bool parentOf(const std::wstring& path, std::wstring& parent) {
    if (isRoot(path)) return false;
    parent = directoryName(path);
    return true;
}

std::wstring joinPath(const std::wstring& parent, const std::wstring& name) {
    if (!parent.empty() && isSeparator(parent.back())) return parent + name;
    return parent + L'\\' + name;
}

int relativeDepth(const std::wstring& path, const std::wstring& base) {
    if (path == base) return 0;
    std::wstring prefix = (!base.empty() && base.back() == L'\\') ? base : base + L'\\';
    if (path.size() <= prefix.size() || path.compare(0, prefix.size(), prefix) != 0) {
        // Python: "C:\Users\" starts with itself but splits into one empty part.
        if (path == prefix) return 1;
        return -1;
    }
    int levels = 1;
    for (size_t i = prefix.size(); i < path.size(); ++i) {
        if (path[i] == L'\\') ++levels;
    }
    return levels;
}

std::vector<Crumb> crumbs(const std::wstring& path) {
    std::vector<std::wstring> chain{path};
    while (!isRoot(chain.back())) {
        std::wstring parent = directoryName(chain.back());
        if (parent == chain.back() || parent.empty()) break;
        chain.push_back(parent);
    }
    std::vector<Crumb> result;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        result.push_back({displayName(*it), *it});
    }
    return result;
}

std::wstring displayName(const std::wstring& path) {
    if (isRoot(path)) {
        std::wstring name = path;
        while (!name.empty() && isSeparator(name.back())) name.pop_back();
        return name.empty() ? path : name;
    }
    return baseName(path);
}

bool normalizePath(const std::wstring& input, std::wstring& normalized) {
    std::wstring text = input;
    // Trim spaces and quotes that come with pasted paths.
    while (!text.empty() && (text.back() == L' ' || text.back() == L'"')) text.pop_back();
    size_t start = 0;
    while (start < text.size() && (text[start] == L' ' || text[start] == L'"')) ++start;
    text = text.substr(start);
    if (text.rfind(L"\\\\?\\UNC\\", 0) == 0) {
        text = L"\\\\" + text.substr(8);
    } else if (text.rfind(L"\\\\?\\", 0) == 0) {
        text = text.substr(4);
    }
    bool absolute = (text.size() >= 3 && text[1] == L':' && isSeparator(text[2])) ||
                    (text.size() >= 2 && isSeparator(text[0]) && isSeparator(text[1]));
    if (!absolute) return false;
    for (auto& c : text) {
        if (c == L'/') c = L'\\';
    }
    DWORD needed = GetFullPathNameW(text.c_str(), 0, nullptr, nullptr);
    if (needed == 0) return false;
    std::wstring full(needed, L'\0');
    DWORD written = GetFullPathNameW(text.c_str(), needed, &full[0], nullptr);
    if (written == 0 || written >= needed) return false;
    full.resize(written);
    while (full.size() > 1 && full.back() == L'\\' && !isRoot(full)) full.pop_back();
    if (full.size() >= 2 && full[1] == L':') full[0] = static_cast<wchar_t>(towupper(full[0]));
    normalized = full;
    return true;
}

std::wstring extendedPath(const std::wstring& path) {
    if (path.rfind(L"\\\\?\\", 0) == 0) return path;
    if (path.rfind(L"\\\\", 0) == 0) return L"\\\\?\\UNC\\" + path.substr(2);
    return L"\\\\?\\" + path;
}

}  // namespace ds

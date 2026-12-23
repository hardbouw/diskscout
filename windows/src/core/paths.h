// Path helpers that give exactly the strings Python's ntpath gives in app.py, because
// paths are the keys of the remembered sizes shared with the web version
// (%LOCALAPPDATA%\DiskScout\sizes.json).
#pragma once

#include <string>
#include <vector>

namespace ds {

struct SplitPath {
    std::wstring parent;  // "" for a root
    std::wstring name;    // the root itself for a root ("C:\")
};

struct Crumb {
    std::wstring name;
    std::wstring path;
};

// True for drive roots ("C:\") and share roots ("\\server\share\"): ntpath.dirname(p) == p.
bool isRoot(const std::wstring& path);
// ntpath.dirname.
std::wstring directoryName(const std::wstring& path);
// ntpath.basename.
std::wstring baseName(const std::wstring& path);
// app.py split_path: ("", path) for a root, otherwise (dirname, basename).
SplitPath splitPath(const std::wstring& path);
// app.py parent_of: false for a root.
bool parentOf(const std::wstring& path, std::wstring& parent);
// parent + "\" + name, without doubling the backslash after a root.
std::wstring joinPath(const std::wstring& parent, const std::wstring& name);
// How many levels `path` is below `base`, or -1 when it isn't inside it (app.py relative_depth).
int relativeDepth(const std::wstring& path, const std::wstring& base);
// The folders from the root down to `path` (app.py crumbs). The root is named "C:".
std::vector<Crumb> crumbs(const std::wstring& path);
// The last component, or the root without its trailing backslash ("C:").
std::wstring displayName(const std::wstring& path);

// A typed or remembered path in the one spelling the cache uses: absolute, "." and ".."
// resolved, no trailing backslash except on a root, drive letter in capitals
// (app.py validate_directory). Returns false when it isn't an absolute path.
bool normalizePath(const std::wstring& input, std::wstring& normalized);

// The \\?\ form, so folders deeper than 260 characters open (winfs.extended_path).
std::wstring extendedPath(const std::wstring& path);

}  // namespace ds

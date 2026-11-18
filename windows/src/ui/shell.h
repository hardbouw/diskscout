// What the app asks of the Windows shell: icons, opening files, Show in Explorer, the
// clipboard, the folder picker and link targets. Everything here exists on Windows 7.
#pragma once

#include <windows.h>
#include <commctrl.h>

#include <string>
#include <vector>

#include "core/listing.h"

namespace ds {

// The shell's own small-icon list, shared by the table and the sidebar. Never destroy it.
HIMAGELIST systemImageList();

// An icon by file type (never reading the file, so OneDrive files aren't downloaded).
int iconIndexFor(const Entry& entry);
// The real icon of a folder or drive root (the sidebar: Home, drives).
int iconIndexForPath(const std::wstring& path);
// The shortcut-arrow overlay, for links (an overlay image index, or 0 when unknown).
int linkOverlayIndex();

// Opens a file with its default app (Windows shows Open With when there is none).
void openWithDefaultApp(HWND owner, const std::wstring& path);
// Opens an Explorer window with the items selected. All of them must be in `folder`.
void showInExplorer(HWND owner, const std::wstring& folder, const std::vector<std::wstring>& paths);
// Puts text on the clipboard.
bool copyToClipboard(HWND owner, const std::wstring& text);
// The Choose Folder dialog. False when cancelled.
bool chooseFolder(HWND owner, const std::wstring& initial, std::wstring& chosen);
// Where a symbolic link or junction points, as a normal path. False when it can't be
// resolved (a broken link, or a volume without a drive letter).
bool resolveLink(const std::wstring& path, std::wstring& target);

}  // namespace ds

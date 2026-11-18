// The sidebar: Locations (Home) and Drives in a TreeView with Explorer's look, and the
// current drive's free space at the bottom.
#pragma once

#include <windows.h>
#include <commctrl.h>

#include <cstdint>
#include <string>
#include <vector>

#include "core/winfs.h"

namespace ds {

// Sent to the parent with SendMessage; lParam is a const std::wstring* path.
constexpr UINT WM_SIDEBAR_NAVIGATE = WM_APP + 11;

class Sidebar {
public:
    bool create(HWND parent, int treeId, int barId, int labelId);
    HWND tree() const { return tree_; }
    HWND label() const { return label_; }

    void setLocations(const std::wstring& home, const std::vector<Drive>& drives);
    // Highlights the location that holds `path` (Home, or its drive).
    void selectFor(const std::wstring& path);
    // The free-space bar; `total` 0 hides it.
    void setVolume(uint64_t total, uint64_t free);
    // WM_DRAWITEM for the free-space bar.
    void drawBar(const DRAWITEMSTRUCT& draw);
    HWND bar() const { return bar_; }
    void layout(const RECT& area, UINT dpi);
    void setFont(HFONT font, HFONT headerFont);
    void applyTheme();

    bool handleNotify(NMHDR* header, LRESULT& result);

private:
    void navigateTo(HTREEITEM item);
    std::wstring pathOf(HTREEITEM item) const;

    HWND tree_ = nullptr;
    HWND bar_ = nullptr;
    HWND label_ = nullptr;
    HFONT headerFont_ = nullptr;
    std::wstring home_;
    std::vector<Drive> drives_;
    std::vector<std::wstring> paths_;  // item lParam - 1 indexes this; 0 marks a heading
    bool selecting_ = false;
    bool hasVolume_ = false;
    int usedPerMille_ = 0;
};

}  // namespace ds

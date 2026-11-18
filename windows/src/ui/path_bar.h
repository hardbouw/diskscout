// The path bar: one clickable crumb per folder from the drive down, like Explorer's
// address bar. Clicking the empty part (or Ctrl+L, Alt+D, F4) turns it into a box where a
// path can be typed; Enter goes there, Esc goes back to the crumbs.
#pragma once

#include <windows.h>

#include <string>
#include <vector>

#include "core/paths.h"

namespace ds {

// Sent to the parent with SendMessage; lParam is a const std::wstring* holding the path
// that was clicked or typed (typed text isn't checked yet).
constexpr UINT WM_PATHBAR_NAVIGATE = WM_APP + 10;

class PathBar {
public:
    bool create(HWND parent, int id);
    HWND handle() const { return window_; }

    // `rootLabel` names the first crumb (the drive, "Local Disk (C:)").
    void setPath(const std::wstring& path, const std::wstring& rootLabel);
    void setFont(HFONT font, UINT dpi);
    void startEditing();
    bool isEditing() const { return edit_ != nullptr; }
    void applyTheme();

private:
    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK editProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    void layout();
    void paint(HDC dc);
    int hitTest(POINT point) const;
    void navigate(const std::wstring& path);
    void finishEditing(bool go);

    struct Item {
        std::wstring label;
        std::wstring path;
        RECT rect;
        bool visible;
    };

    HWND window_ = nullptr;
    HWND edit_ = nullptr;
    HFONT font_ = nullptr;
    UINT dpi_ = 96;
    std::wstring path_;
    std::wstring rootLabel_;
    std::vector<Item> items_;
    bool overflow_ = false;
    RECT overflowRect_{};
    std::wstring overflowPath_;
    int hover_ = -2;     // item index, -1 for the overflow "…", -2 for none
    int pressed_ = -2;
    bool tracking_ = false;
};

}  // namespace ds

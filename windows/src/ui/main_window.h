// The Disk Scout window. W0: the frame, menu bar, DPI handling and About; the sidebar,
// toolbar, table and status bar arrive in W2.
#pragma once

#include <windows.h>

#include "win7.h"

namespace ds {

class MainWindow {
public:
    // Registers the window class and creates the (hidden) window. Returns nullptr on failure.
    static MainWindow* create(HINSTANCE instance);

    HWND handle() const { return window_; }
    void show(int showCommand);

private:
    explicit MainWindow(HINSTANCE instance) : instance_(instance) {}

    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handleMessage(UINT message, WPARAM wParam, LPARAM lParam);

    void onCreate();
    void onDpiChanged(UINT dpi, const RECT* suggested);
    void onPaint();
    void onCommand(int id);
    void showAbout();

    HINSTANCE instance_;
    HWND window_ = nullptr;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;
    HFONT font_ = nullptr;
    HFONT titleFont_ = nullptr;
};

}  // namespace ds

// DPI helpers that work from Windows 7 (system DPI) to Windows 11 (per monitor).
#pragma once

#include <windows.h>

namespace ds {

// The DPI of the monitor `window` is on (Windows 10 1607 and later), otherwise the system DPI.
UINT dpiForWindow(HWND window);

// `value` at 96 DPI, scaled to `dpi`.
int scale(int value, UINT dpi);

// The system message font (Segoe UI 9 pt on Windows 7 to 11) at `dpi`. The caller owns it.
HFONT createMessageFont(UINT dpi);

}  // namespace ds

// Look and feel: the Explorer theme on lists, the icon font for toolbar glyphs, and
// (Windows 10 1809 and later) dark mode. uxtheme.dll and dwmapi.dll aren't Windows
// "known DLLs", so they're loaded from System32 at runtime rather than imported.
#pragma once

#include <windows.h>
#include <commctrl.h>

namespace ds {

// The Explorer look for a ListView or TreeView (hover and selection like Explorer's).
void setExplorerTheme(HWND control);

enum class Glyph { Back, Forward, Up, Refresh, Info };

// The best icon font Windows has: Segoe Fluent Icons (11), Segoe MDL2 Assets (10),
// otherwise Segoe UI Symbol (7 and 8). `pixelHeight` is the glyph size.
HFONT createIconFont(int pixelHeight);
// The text that draws `glyph` in the font from createIconFont().
const wchar_t* glyphText(Glyph glyph);
// Toolbar images: each glyph drawn in `color`, `size` pixels square, with smooth edges.
HIMAGELIST createGlyphImageList(const Glyph* glyphs, int count, int size, COLORREF color);

// Colours the window uses, following dark mode when it's on (W8).
struct Palette {
    COLORREF window;      // list, sidebar and toolbar background
    COLORREF text;
    COLORREF grayText;
    COLORREF border;
    COLORREF hover;
    COLORREF pressed;
    COLORREF bar;         // the % of Folder bars
    COLORREF barTrack;
    COLORREF accent;
};

bool darkModeEnabled();
const Palette& palette();
// Re-reads the system's light/dark setting; true when it changed.
bool refreshDarkMode();
// Applies dark or light to a top-level window's title bar and to a control.
void applyWindowTheme(HWND window);
void applyControlTheme(HWND control, bool explorerStyle);
// Lets menus follow dark mode (call once at startup).
void allowDarkMenus();
// A brush in the palette's window colour (owned by the palette; don't delete).
HBRUSH windowBrush();

}  // namespace ds

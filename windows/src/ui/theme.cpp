#include "ui/theme.h"

#include <cwchar>

#include "core/win7.h"

namespace ds {
namespace {

enum class IconFontKind { Fluent, Mdl2, Symbol };

IconFontKind iconFontKind() {
    static IconFontKind kind = [] {
        auto exists = [](const wchar_t* face) {
            LOGFONTW font{};
            font.lfCharSet = DEFAULT_CHARSET;
            wcscpy_s(font.lfFaceName, face);
            bool found = false;
            HDC screen = GetDC(nullptr);
            EnumFontFamiliesExW(screen, &font, [](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM found) -> int {
                *reinterpret_cast<bool*>(found) = true;
                return 0;
            }, reinterpret_cast<LPARAM>(&found), 0);
            ReleaseDC(nullptr, screen);
            return found;
        };
        if (exists(L"Segoe Fluent Icons")) return IconFontKind::Fluent;
        if (exists(L"Segoe MDL2 Assets")) return IconFontKind::Mdl2;
        return IconFontKind::Symbol;
    }();
    return kind;
}

// --- Dark mode (Windows 10 1809 and later) --------------------------------------------
// These uxtheme exports have no names, only ordinals, and are what Explorer and Notepad
// use. Every call is guarded, so Windows 7 and 8 never reach them.

enum class PreferredAppMode { Default, AllowDark, ForceDark, ForceLight };
using SetPreferredAppModeFn = PreferredAppMode(WINAPI*)(PreferredAppMode);
using AllowDarkModeForWindowFn = bool(WINAPI*)(HWND, bool);
using RefreshImmersiveColorPolicyStateFn = void(WINAPI*)();
using FlushMenuThemesFn = void(WINAPI*)();
using SetWindowThemeFn = HRESULT(WINAPI*)(HWND, LPCWSTR, LPCWSTR);
using DwmSetWindowAttributeFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);

DWORD windowsBuild() {
    static DWORD build = [] {
        OSVERSIONINFOW info{};
        info.dwOSVersionInfoSize = sizeof(info);
        const auto rtlGetVersion = optionalFunction<RtlGetVersionFn>(L"ntdll.dll", "RtlGetVersion");
        if (!rtlGetVersion || rtlGetVersion(&info) != 0) return DWORD{0};
        return info.dwMajorVersion >= 10 ? info.dwBuildNumber : DWORD{0};
    }();
    return build;
}

HMODULE uxtheme() {
    static HMODULE module = [] {
        HMODULE loaded = GetModuleHandleW(L"uxtheme.dll");
        return loaded ? loaded : loadSystemLibrary(L"uxtheme.dll");
    }();
    return module;
}

template <typename Function>
Function uxthemeOrdinal(WORD ordinal) {
    HMODULE module = uxtheme();
    if (!module) return nullptr;
    return reinterpret_cast<Function>(reinterpret_cast<void*>(GetProcAddress(module, MAKEINTRESOURCEA(ordinal))));
}

bool darkModeSupported() { return windowsBuild() >= 17763; }

bool highContrast() {
    HIGHCONTRASTW contrast{};
    contrast.cbSize = sizeof(contrast);
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
           (contrast.dwFlags & HCF_HIGHCONTRASTON);
}

bool systemPrefersDark() {
    if (!darkModeSupported() || highContrast()) return false;
    // DISKSCOUT_THEME=dark or light overrides the system setting (for testing both).
    wchar_t forced[16] = {};
    if (GetEnvironmentVariableW(L"DISKSCOUT_THEME", forced, 16)) {
        if (_wcsicmp(forced, L"dark") == 0) return true;
        if (_wcsicmp(forced, L"light") == 0) return false;
    }
    DWORD value = 1;
    DWORD size = sizeof(value);
    LONG result = RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                               L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size);
    return result == ERROR_SUCCESS && value == 0;
}

bool dark = false;
Palette current{};
HBRUSH brush = nullptr;

COLORREF blend(COLORREF a, COLORREF b, int percentB) {
    auto mix = [&](int x, int y) { return (x * (100 - percentB) + y * percentB) / 100; };
    return RGB(mix(GetRValue(a), GetRValue(b)), mix(GetGValue(a), GetGValue(b)), mix(GetBValue(a), GetBValue(b)));
}

void buildPalette() {
    if (dark) {
        current.window = RGB(32, 32, 32);
        current.text = RGB(255, 255, 255);
        current.grayText = RGB(170, 170, 170);
        current.border = RGB(75, 75, 75);
        current.hover = RGB(55, 55, 55);
        current.pressed = RGB(70, 70, 70);
        current.bar = RGB(76, 160, 255);
        current.barTrack = RGB(60, 60, 60);
        current.accent = RGB(76, 160, 255);
    } else {
        current.window = GetSysColor(COLOR_WINDOW);
        current.text = GetSysColor(COLOR_WINDOWTEXT);
        current.grayText = GetSysColor(COLOR_GRAYTEXT);
        current.border = blend(GetSysColor(COLOR_WINDOW), GetSysColor(COLOR_WINDOWTEXT), 22);
        current.hover = blend(GetSysColor(COLOR_WINDOW), GetSysColor(COLOR_HIGHLIGHT), 12);
        current.pressed = blend(GetSysColor(COLOR_WINDOW), GetSysColor(COLOR_HIGHLIGHT), 25);
        current.bar = GetSysColor(COLOR_HIGHLIGHT);
        current.barTrack = blend(GetSysColor(COLOR_WINDOW), GetSysColor(COLOR_WINDOWTEXT), 10);
        current.accent = GetSysColor(COLOR_HIGHLIGHT);
        if (highContrast()) {
            current.border = GetSysColor(COLOR_WINDOWTEXT);
            current.hover = current.pressed = GetSysColor(COLOR_HIGHLIGHT);
            current.barTrack = GetSysColor(COLOR_WINDOW);
        }
    }
    if (brush) DeleteObject(brush);
    brush = CreateSolidBrush(current.window);
}

bool initialised = false;

void ensureInitialised() {
    if (initialised) return;
    initialised = true;
    dark = systemPrefersDark();
    buildPalette();
}

}  // namespace

void setExplorerTheme(HWND control) {
    static const auto setWindowTheme = [] {
        HMODULE module = uxtheme();
        return module ? reinterpret_cast<SetWindowThemeFn>(reinterpret_cast<void*>(GetProcAddress(module, "SetWindowTheme")))
                      : nullptr;
    }();
    if (setWindowTheme) setWindowTheme(control, L"Explorer", nullptr);
}

HFONT createIconFont(int pixelHeight) {
    LOGFONTW font{};
    font.lfHeight = -pixelHeight;
    font.lfWeight = FW_NORMAL;
    font.lfCharSet = DEFAULT_CHARSET;
    font.lfQuality = CLEARTYPE_QUALITY;
    switch (iconFontKind()) {
    case IconFontKind::Fluent: wcscpy_s(font.lfFaceName, L"Segoe Fluent Icons"); break;
    case IconFontKind::Mdl2: wcscpy_s(font.lfFaceName, L"Segoe MDL2 Assets"); break;
    case IconFontKind::Symbol: wcscpy_s(font.lfFaceName, L"Segoe UI Symbol"); break;
    }
    return CreateFontIndirectW(&font);
}

const wchar_t* glyphText(Glyph glyph) {
    bool symbol = iconFontKind() == IconFontKind::Symbol;
    switch (glyph) {
    case Glyph::Back: return symbol ? L"←" : L"";
    case Glyph::Forward: return symbol ? L"→" : L"";
    case Glyph::Up: return symbol ? L"↑" : L"";
    case Glyph::Refresh: return symbol ? L"↻" : L"";
    case Glyph::Info: return symbol ? L"ℹ" : L"";
    }
    return L"";
}

HIMAGELIST createGlyphImageList(const Glyph* glyphs, int count, int size, COLORREF color) {
    HIMAGELIST list = ImageList_Create(size, size, ILC_COLOR32, count, 0);
    if (!list) return nullptr;
    LOGFONTW logical{};
    HFONT font = createIconFont(size * 3 / 4);
    GetObjectW(font, sizeof(logical), &logical);
    DeleteObject(font);
    logical.lfQuality = ANTIALIASED_QUALITY;  // grey edges, so they work as an alpha mask
    font = CreateFontIndirectW(&logical);
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    ReleaseDC(nullptr, screen);
    HGDIOBJ oldFont = SelectObject(dc, font);
    for (int i = 0; i < count; ++i) {
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = size;
        info.bmiHeader.biHeight = -size;  // top-down
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!bitmap || !bits) continue;
        HGDIOBJ oldBitmap = SelectObject(dc, bitmap);
        RECT rect{0, 0, size, size};
        FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        DrawTextW(dc, glyphText(glyphs[i]), -1, &rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        GdiFlush();
        // White-on-black coverage becomes alpha; the colour is premultiplied, as the image list wants.
        auto* pixel = static_cast<unsigned char*>(bits);
        for (int p = 0; p < size * size; ++p, pixel += 4) {
            unsigned alpha = pixel[1];  // green carries the coverage
            pixel[0] = static_cast<unsigned char>(GetBValue(color) * alpha / 255);
            pixel[1] = static_cast<unsigned char>(GetGValue(color) * alpha / 255);
            pixel[2] = static_cast<unsigned char>(GetRValue(color) * alpha / 255);
            pixel[3] = static_cast<unsigned char>(alpha);
        }
        SelectObject(dc, oldBitmap);
        ImageList_Add(list, bitmap, nullptr);
        DeleteObject(bitmap);
    }
    SelectObject(dc, oldFont);
    DeleteObject(font);
    DeleteDC(dc);
    return list;
}

bool darkModeEnabled() {
    ensureInitialised();
    return dark;
}

const Palette& palette() {
    ensureInitialised();
    return current;
}

HBRUSH windowBrush() {
    ensureInitialised();
    return brush;
}

bool refreshDarkMode() {
    ensureInitialised();
    if (const auto refresh = uxthemeOrdinal<RefreshImmersiveColorPolicyStateFn>(104); refresh && darkModeSupported()) {
        refresh();
    }
    bool wasDark = dark;
    dark = systemPrefersDark();
    buildPalette();  // system colours may have changed too
    if (const auto flush = uxthemeOrdinal<FlushMenuThemesFn>(136); flush && darkModeSupported()) flush();
    return wasDark != dark;
}

void allowDarkMenus() {
    if (!darkModeSupported()) return;
    // Ordinal 135 is SetPreferredAppMode from 1903 on, AllowDarkModeForApp(bool) on 1809;
    // passing 1 means "allow dark" to both.
    if (const auto setMode = uxthemeOrdinal<SetPreferredAppModeFn>(135)) setMode(PreferredAppMode::AllowDark);
}

void applyWindowTheme(HWND window) {
    ensureInitialised();
    if (!darkModeSupported()) return;
    if (const auto allow = uxthemeOrdinal<AllowDarkModeForWindowFn>(133)) allow(window, dark);
    static const auto setAttribute = optionalFunction<DwmSetWindowAttributeFn>(L"dwmapi.dll", "DwmSetWindowAttribute");
    if (setAttribute) {
        BOOL value = dark ? TRUE : FALSE;
        // DWMWA_USE_IMMERSIVE_DARK_MODE: 20 from Windows 10 2004, 19 before.
        if (FAILED(setAttribute(window, 20, &value, sizeof(value)))) setAttribute(window, 19, &value, sizeof(value));
    }
}

void applyControlTheme(HWND control, bool explorerStyle) {
    ensureInitialised();
    static const auto setWindowTheme = [] {
        HMODULE module = uxtheme();
        return module ? reinterpret_cast<SetWindowThemeFn>(reinterpret_cast<void*>(GetProcAddress(module, "SetWindowTheme")))
                      : nullptr;
    }();
    if (!setWindowTheme) return;
    if (darkModeSupported()) {
        if (const auto allow = uxthemeOrdinal<AllowDarkModeForWindowFn>(133)) allow(control, dark);
    }
    if (dark) {
        wchar_t className[64] = {};
        GetClassNameW(control, className, 64);
        // Combo boxes and list headers have their own dark themes; the rest use Explorer's.
        const wchar_t* theme = L"DarkMode_Explorer";
        if (wcscmp(className, L"ComboBox") == 0) theme = L"DarkMode_CFD";
        if (wcscmp(className, WC_HEADERW) == 0) theme = windowsBuild() >= 18362 ? L"DarkMode_ItemsView" : L"ItemsView";
        setWindowTheme(control, theme, nullptr);
    } else {
        setWindowTheme(control, explorerStyle ? L"Explorer" : nullptr, nullptr);
    }
    SendMessageW(control, WM_THEMECHANGED, 0, 0);
}

}  // namespace ds

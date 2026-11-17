#include "ui/main_window.h"

#include <string>

#include "resource.h"
#include "ui/dpi.h"
#include "win7.h"

namespace ds {
namespace {

constexpr wchar_t kClassName[] = L"DiskScoutMainWindow";
constexpr int kDefaultWidth = 1080;  // at 96 DPI, like the Mac and Linux apps
constexpr int kDefaultHeight = 700;
constexpr int kMinWidth = 640;
constexpr int kMinHeight = 420;

HFONT createTitleFont(UINT dpi) {
    HFONT base = createMessageFont(dpi);
    LOGFONTW font{};
    GetObjectW(base, sizeof(font), &font);
    DeleteObject(base);
    font.lfHeight = -scale(20, dpi);
    font.lfWeight = FW_SEMIBOLD;
    return CreateFontIndirectW(&font);
}

}  // namespace

MainWindow* MainWindow::create(HINSTANCE instance) {
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = windowProc;
    windowClass.hInstance = instance;
    windowClass.hIcon = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
        GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    windowClass.hIconSm = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    windowClass.lpszMenuName = MAKEINTRESOURCEW(IDR_MAINMENU);
    windowClass.lpszClassName = kClassName;
    if (!RegisterClassExW(&windowClass)) return nullptr;

    auto* self = new MainWindow(instance);
    HWND window = CreateWindowExW(0, kClassName, L"Disk Scout", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, nullptr, nullptr, instance, self);
    if (!window) {
        delete self;
        return nullptr;
    }
    return self;
}

void MainWindow::show(int showCommand) {
    // The default size is in 96-DPI units; scale it for the monitor the window opened on.
    RECT frame{0, 0, scale(kDefaultWidth, dpi_), scale(kDefaultHeight, dpi_)};
    SetWindowPos(window_, nullptr, 0, 0, frame.right, frame.bottom, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    ShowWindow(window_, showCommand);
    UpdateWindow(window_);
}

LRESULT CALLBACK MainWindow::windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    MainWindow* self = nullptr;
    if (message == WM_NCCREATE) {
        self = static_cast<MainWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    }
    if (!self) return DefWindowProcW(window, message, wParam, lParam);
    LRESULT result = self->handleMessage(message, wParam, lParam);
    if (message == WM_NCDESTROY) {
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        delete self;
    }
    return result;
}

LRESULT MainWindow::handleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_CREATE:
        onCreate();
        return 0;
    case WM_DPICHANGED:
        onDpiChanged(HIWORD(wParam), reinterpret_cast<const RECT*>(lParam));
        return 0;
    case WM_GETMINMAXINFO: {
        auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
        info->ptMinTrackSize.x = scale(kMinWidth, dpi_);
        info->ptMinTrackSize.y = scale(kMinHeight, dpi_);
        return 0;
    }
    case WM_PAINT:
        onPaint();
        return 0;
    case WM_COMMAND:
        onCommand(LOWORD(wParam));
        return 0;
    case WM_DESTROY:
        if (font_) DeleteObject(font_);
        if (titleFont_) DeleteObject(titleFont_);
        font_ = titleFont_ = nullptr;
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(window_, message, wParam, lParam);
    }
}

void MainWindow::onCreate() {
    dpi_ = dpiForWindow(window_);
    font_ = createMessageFont(dpi_);
    titleFont_ = createTitleFont(dpi_);
}

void MainWindow::onDpiChanged(UINT dpi, const RECT* suggested) {
    dpi_ = dpi;
    if (font_) DeleteObject(font_);
    if (titleFont_) DeleteObject(titleFont_);
    font_ = createMessageFont(dpi_);
    titleFont_ = createTitleFont(dpi_);
    SetWindowPos(window_, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
        suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
    InvalidateRect(window_, nullptr, TRUE);
}

void MainWindow::onPaint() {
    PAINTSTRUCT paint;
    HDC dc = BeginPaint(window_, &paint);
    RECT client;
    GetClientRect(window_, &client);
    SetBkMode(dc, TRANSPARENT);

    // Placeholder until the real window contents arrive in W2.
    RECT title = client;
    title.bottom = (client.top + client.bottom) / 2;
    HGDIOBJ old = SelectObject(dc, titleFont_);
    SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
    DrawTextW(dc, L"Disk Scout", -1, &title, DT_CENTER | DT_BOTTOM | DT_SINGLELINE | DT_NOPREFIX);

    RECT note = client;
    note.top = title.bottom + scale(8, dpi_);
    SelectObject(dc, font_);
    SetTextColor(dc, GetSysColor(COLOR_GRAYTEXT));
    DrawTextW(dc, L"The native Windows app is being built. Folders and sizes come next.", -1, &note,
        DT_CENTER | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, old);
    EndPaint(window_, &paint);
}

void MainWindow::onCommand(int id) {
    switch (id) {
    case IDM_EXIT:
        DestroyWindow(window_);
        break;
    case IDM_ABOUT:
        showAbout();
        break;
    default:
        break;
    }
}

void MainWindow::showAbout() {
    std::wstring text = L"Disk Scout " DS_VERSION_STRING_W L"\n\n"
        L"Finds what's taking up space on your drives.\n"
        L"Read-only: it never deletes, moves or uploads anything.";
    MessageBoxW(window_, text.c_str(), L"About Disk Scout", MB_OK | MB_ICONINFORMATION);
}

}  // namespace ds

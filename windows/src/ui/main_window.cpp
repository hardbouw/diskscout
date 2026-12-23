#include "ui/main_window.h"

#include <commctrl.h>
#include <dbt.h>
#include <process.h>
#include <windowsx.h>

#include <algorithm>

#include "core/fileio.h"
#include "core/format.h"
#include "core/paths.h"
#include "resource.h"
#include "ui/dialogs.h"
#include "ui/dpi.h"
#include "ui/shell.h"
#include "ui/theme.h"

namespace ds {
namespace {

constexpr int kDefaultWidth = 1080;  // at 96 DPI, like the Mac and Linux apps
constexpr int kDefaultHeight = 700;
constexpr int kMinWidth = 640;
constexpr int kMinHeight = 420;
constexpr int kMinSidebar = 150;
constexpr int kMaxSidebar = 480;

constexpr UINT WM_LISTED = WM_APP + 20;
constexpr UINT_PTR kPollTimer = 1;
constexpr UINT_PTR kDrivesTimer = 2;
constexpr UINT kPollMilliseconds = 400;  // as in the Mac and Linux apps

// --- The undocumented messages Windows uses to draw the menu bar ----------------------
// Handling them is the only way to give the menu bar a dark background (Notepad++ and
// others do the same). They're handled only while dark mode is on.
constexpr UINT WM_UAHDRAWMENU = 0x0091;
constexpr UINT WM_UAHDRAWMENUITEM = 0x0092;

struct UahMenu {
    HMENU menu;
    HDC dc;
    DWORD flags;
};
struct UahSize {
    DWORD cx;
    DWORD cy;
};
union UahMenuItemMetrics {
    UahSize bar[2];
    UahSize popup[4];
};
struct UahMenuPopupMetrics {
    DWORD widths[4];
    DWORD updateMaxWidths : 2;
};
struct UahMenuItem {
    int position;
    UahMenuItemMetrics metrics;
    UahMenuPopupMetrics popupMetrics;
};
struct UahDrawMenuItem {
    DRAWITEMSTRUCT draw;
    UahMenu menu;
    UahMenuItem item;
};

int textWidth(HWND window, HFONT font, const std::wstring& text) {
    HDC dc = GetDC(window);
    HGDIOBJ old = SelectObject(dc, font);
    SIZE size{};
    GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &size);
    SelectObject(dc, old);
    ReleaseDC(window, dc);
    return size.cx;
}

int fontHeight(HWND window, HFONT font) {
    HDC dc = GetDC(window);
    HGDIOBJ old = SelectObject(dc, font);
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, old);
    ReleaseDC(window, dc);
    return metrics.tmHeight;
}

void fillRect(HDC dc, const RECT& rect, COLORREF color) {
    HBRUSH brush = CreateSolidBrush(color);
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
}

bool controlDown() { return (GetKeyState(VK_CONTROL) & 0x8000) != 0; }

}  // namespace

// --- Listing on a background thread -----------------------------------------------------

struct MainWindow::ListingResult {
    HWND window = nullptr;
    int token = 0;
    std::wstring path;
    std::shared_ptr<SizeCache> cache;
    bool ok = false;
    DWORD error = 0;
    std::vector<Entry> entries;
    uint64_t volumeTotal = 0;
    uint64_t volumeFree = 0;
    bool hasTotal = false;
    Remembered total;
};

unsigned __stdcall MainWindow::listingThread(void* argument) {
    auto* result = static_cast<ListingResult*>(argument);
    result->ok = listDirectory(result->path, *result->cache, result->entries, result->error);
    volumeUsage(result->path, result->volumeTotal, result->volumeFree);
    result->hasTotal = result->cache->get(result->path, result->total);
    result->cache.reset();
    if (!PostMessageW(result->window, WM_LISTED, 0, reinterpret_cast<LPARAM>(result))) delete result;
    return 0;
}

// --- Creation ---------------------------------------------------------------------------

MainWindow* MainWindow::create(HINSTANCE instance, const std::wstring& startFolder) {
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = windowProc;
    windowClass.hInstance = instance;
    windowClass.hIcon = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
        GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    windowClass.hIconSm = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hbrBackground = nullptr;  // painted in WM_PAINT
    windowClass.lpszMenuName = MAKEINTRESOURCEW(IDR_MAINMENU);
    windowClass.lpszClassName = kClassName;
    if (!RegisterClassExW(&windowClass)) return nullptr;

    auto* self = new MainWindow(instance);
    self->startFolder_ = startFolder;
    HWND window = CreateWindowExW(WS_EX_CONTROLPARENT, kClassName, L"Disk Scout", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, nullptr, nullptr, instance, self);
    if (!window) {
        delete self;
        return nullptr;
    }
    return self;
}

void MainWindow::show(int showCommand) {
    restorePlacement();
    if (settings_.hasWindow && settings_.maximized && (showCommand == SW_SHOWNORMAL || showCommand == SW_SHOWDEFAULT)) {
        showCommand = SW_SHOWMAXIMIZED;
    }
    ShowWindow(window_, showCommand);
    UpdateWindow(window_);
    SetFocus(fileList_.handle());
}

void MainWindow::restorePlacement() {
    if (settings_.hasWindow) {
        RECT saved{settings_.windowLeft, settings_.windowTop, settings_.windowLeft + settings_.windowWidth,
                   settings_.windowTop + settings_.windowHeight};
        // Only where a monitor still is (a laptop away from its second screen).
        if (MonitorFromRect(&saved, MONITOR_DEFAULTTONULL)) {
            WINDOWPLACEMENT placement{};
            placement.length = sizeof(placement);
            GetWindowPlacement(window_, &placement);
            placement.rcNormalPosition = saved;
            placement.showCmd = SW_HIDE;
            SetWindowPlacement(window_, &placement);
            return;
        }
    }
    SetWindowPos(window_, nullptr, 0, 0, scale(kDefaultWidth, dpi_), scale(kDefaultHeight, dpi_),
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void MainWindow::rememberPlacement() {
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    if (!GetWindowPlacement(window_, &placement)) return;
    settings_.hasWindow = true;
    settings_.windowLeft = placement.rcNormalPosition.left;
    settings_.windowTop = placement.rcNormalPosition.top;
    settings_.windowWidth = placement.rcNormalPosition.right - placement.rcNormalPosition.left;
    settings_.windowHeight = placement.rcNormalPosition.bottom - placement.rcNormalPosition.top;
    settings_.maximized = placement.showCmd == SW_SHOWMAXIMIZED || (placement.flags & WPF_RESTORETOMAXIMIZED);
}

LRESULT CALLBACK MainWindow::windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    MainWindow* self = nullptr;
    if (message == WM_NCCREATE) {
        self = static_cast<MainWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        // Windows 10 1607: scale the title bar and menu with the monitor (per-monitor v1).
        using EnableScalingFn = BOOL(WINAPI*)(HWND);
        static const auto enableScaling = optionalFunction<EnableScalingFn>(L"user32.dll", "EnableNonClientDpiScaling");
        if (enableScaling) enableScaling(window);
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

void MainWindow::onCreate() {
    dpi_ = dpiForWindow(window_);
    settings_ =Settings::loadFrom(Settings::defaultFile());
    cache_ = std::make_shared<SizeCache>(SizeCache::defaultFile());
    cache_->load();
    home_ = homeFolder();
    createFonts();
    createControls();
    applyFonts();
    applyTheme();
    fileList_.setSort(settings_.sortColumn, settings_.sortAscending);
    refreshDrives();

    // Start in a folder from the command line, else the last folder, else Home.
    std::wstring start;
    for (const std::wstring& candidate : {startFolder_, settings_.lastPath}) {
        std::wstring normalized;
        DWORD attributes = 0, tag = 0, error = 0;
        if (!candidate.empty() && normalizePath(candidate, normalized) &&
            itemInfo(normalized, attributes, tag, error) && (attributes & FILE_ATTRIBUTE_DIRECTORY) &&
            !isLink(attributes, tag)) {
            start = normalized;
            break;
        }
    }
    open(start.empty() ? home_ : start, false);
}

void MainWindow::createFonts() {
    font_ = createMessageFont(dpi_);
    LOGFONTW logical{};
    GetObjectW(font_, sizeof(logical), &logical);
    logical.lfWeight = FW_SEMIBOLD;
    boldFont_ = CreateFontIndirectW(&logical);
    logical.lfWeight = FW_NORMAL;
    logical.lfHeight = logical.lfHeight * 4 / 3;
    messageFont_ = CreateFontIndirectW(&logical);
}

void MainWindow::destroyFonts() {
    for (HFONT* font : {&font_, &boldFont_, &messageFont_}) {
        if (*font) DeleteObject(*font);
        *font = nullptr;
    }
}

void MainWindow::createControls() {
    auto child = [&](const wchar_t* className, const wchar_t* text, DWORD style, int id) {
        return CreateWindowExW(0, className, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, window_,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance_, nullptr);
    };

    // Back, Forward, Up, Refresh: a flat toolbar with glyphs from the icon font.
    navToolbar_ = child(TOOLBARCLASSNAMEW, L"Navigation",
                        TBSTYLE_FLAT | TBSTYLE_LIST | TBSTYLE_TOOLTIPS | CCS_NORESIZE | CCS_NODIVIDER | CCS_NOPARENTALIGN,
                        IDC_NAV_TOOLBAR);
    SendMessageW(navToolbar_, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
    // Mixed buttons: the text isn't drawn, but it's the tooltip and what screen readers say.
    SendMessageW(navToolbar_, TB_SETEXTENDEDSTYLE, 0, TBSTYLE_EX_MIXEDBUTTONS);
    const struct { int id; const wchar_t* name; } buttons[] = {
        {IDM_BACK, L"Back (Alt+Left)"}, {IDM_FORWARD, L"Forward (Alt+Right)"},
        {IDM_ENCLOSING_FOLDER, L"Enclosing folder (Alt+Up)"}, {IDM_REFRESH, L"Refresh (F5)"}};
    int image = 0;
    for (const auto& button : buttons) {
        TBBUTTON item{};
        item.iBitmap = image++;
        item.idCommand = button.id;
        item.fsState = TBSTATE_ENABLED;
        item.fsStyle = BTNS_BUTTON;
        item.iString = reinterpret_cast<INT_PTR>(button.name);
        SendMessageW(navToolbar_, TB_ADDBUTTONSW, 1, reinterpret_cast<LPARAM>(&item));
    }

    pathBar_.create(window_, IDC_PATH_BAR);
    calculateButton_ = child(L"BUTTON", L"Calculate Sizes", WS_TABSTOP | BS_PUSHBUTTON, IDC_CALCULATE_BUTTON);
    // The checkbox has no text of its own: a themed checkbox ignores the text colour,
    // which would leave black text in dark mode. Its label toggles it too.
    autoCheck_ = child(L"BUTTON", L"", WS_TABSTOP | BS_AUTOCHECKBOX, IDC_AUTO_CHECK);
    autoLabel_ = child(L"STATIC", L"Auto-calculate", SS_NOTIFY | SS_LEFT | SS_CENTERIMAGE | SS_NOPREFIX, IDC_AUTO_LABEL);
    depthLabel_ = child(L"STATIC", L"Depth", SS_LEFT | SS_CENTERIMAGE | SS_NOPREFIX, IDC_DEPTH_LABEL);
    depthCombo_ = child(L"COMBOBOX", L"Depth", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, IDC_DEPTH_COMBO);
    for (int level = 1; level <= kMaxDepth; ++level) {
        std::wstring text = std::to_wstring(level) + (level == 1 ? L" level" : L" levels");
        SendMessageW(depthCombo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
    }
    SendMessageW(depthCombo_, CB_SETCURSEL, static_cast<WPARAM>(settings_.depth - 1), 0);
    Button_SetCheck(autoCheck_, settings_.autoCalculate ? BST_CHECKED : BST_UNCHECKED);

    sidebar_.create(window_, IDC_SIDEBAR_TREE, IDC_VOLUME_BAR, IDC_VOLUME_LABEL);
    fileList_.create(window_, IDC_FILE_LIST, dpi_);
    fileList_.setSizeLabel([this](const Entry& entry) {
        FolderState state{path_, &fileList_.entries(), hasSnapshot_ ? &snapshot_ : nullptr, settings_.autoCalculate,
                          unixNow()};
        return state.sizeLabel(entry);
    });
    infoBar_ = CreateWindowExW(0, L"STATIC",
        L"Some folders need administrator rights and can't be read. They're counted as unreadable.",
        WS_CHILD | SS_LEFT | SS_CENTERIMAGE | SS_NOPREFIX | SS_ENDELLIPSIS, 0, 0, 0, 0, window_,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_INFO_BAR)), instance_, nullptr);
}

void MainWindow::applyFonts() {
    for (HWND control : {calculateButton_, autoLabel_, depthLabel_, depthCombo_, infoBar_}) {
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    }
    updateToolbarImages();
    pathBar_.setFont(font_, dpi_);
    sidebar_.setFont(font_, boldFont_);
    SendMessageW(fileList_.handle(), WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
}

void MainWindow::updateToolbarImages() {
    const Glyph glyphs[] = {Glyph::Back, Glyph::Forward, Glyph::Up, Glyph::Refresh};
    int size = scale(16, dpi_);
    HIMAGELIST normal = createGlyphImageList(glyphs, 4, size, palette().text);
    HIMAGELIST disabled = createGlyphImageList(glyphs, 4, size, palette().border);
    SendMessageW(navToolbar_, TB_SETIMAGELIST, 0, reinterpret_cast<LPARAM>(normal));
    SendMessageW(navToolbar_, TB_SETDISABLEDIMAGELIST, 0, reinterpret_cast<LPARAM>(disabled));
    if (navImages_) ImageList_Destroy(navImages_);
    if (navDisabledImages_) ImageList_Destroy(navDisabledImages_);
    navImages_ = normal;
    navDisabledImages_ = disabled;
    int button = scale(32, dpi_);
    SendMessageW(navToolbar_, TB_SETBUTTONSIZE, 0, MAKELPARAM(button, button - scale(2, dpi_)));
    SendMessageW(navToolbar_, TB_AUTOSIZE, 0, 0);
}

void MainWindow::applyTheme() {
    applyWindowTheme(window_);
    updateToolbarImages();
    for (HWND control : {calculateButton_, autoCheck_, depthCombo_}) applyControlTheme(control, false);
    pathBar_.applyTheme();
    sidebar_.applyTheme();
    fileList_.applyTheme();
    DrawMenuBar(window_);
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
}

void MainWindow::layout() {
    RECT client;
    GetClientRect(window_, &client);
    if (client.right <= 0 || client.bottom <= 0) return;
    int margin = scale(8, dpi_);
    int rowHeight = scale(44, dpi_);
    int controlHeight = scale(28, dpi_);
    int statusHeight = fontHeight(window_, font_) + scale(10, dpi_);
    toolbarRect_ = RECT{0, 0, client.right, rowHeight};
    statusRect_ = RECT{0, client.bottom - statusHeight, client.right, client.bottom};
    int centre = rowHeight / 2;

    // Toolbar row, left to right: navigation, the path bar, then the calculation controls.
    DWORD buttonSize = static_cast<DWORD>(SendMessageW(navToolbar_, TB_GETBUTTONSIZE, 0, 0));
    int buttonCount = static_cast<int>(SendMessageW(navToolbar_, TB_BUTTONCOUNT, 0, 0));
    SIZE navSize{static_cast<LONG>(LOWORD(buttonSize)) * buttonCount, static_cast<LONG>(HIWORD(buttonSize))};
    int x = margin / 2;
    MoveWindow(navToolbar_, x, centre - navSize.cy / 2, navSize.cx, navSize.cy, TRUE);
    x += navSize.cx + margin;

    int right = client.right - margin;
    int comboWidth = textWidth(window_, font_, L"6 levels") + scale(40, dpi_);
    RECT comboRect{};
    MoveWindow(depthCombo_, right - comboWidth, 0, comboWidth, scale(200, dpi_), FALSE);
    GetWindowRect(depthCombo_, &comboRect);
    int comboHeight = comboRect.bottom - comboRect.top;
    MoveWindow(depthCombo_, right - comboWidth, centre - comboHeight / 2, comboWidth, scale(200, dpi_), TRUE);
    right -= comboWidth + scale(6, dpi_);
    int depthWidth = textWidth(window_, font_, L"Depth");
    MoveWindow(depthLabel_, right - depthWidth, centre - controlHeight / 2, depthWidth, controlHeight, TRUE);
    right -= depthWidth + margin * 2;
    int autoWidth = textWidth(window_, font_, L"Auto-calculate");
    MoveWindow(autoLabel_, right - autoWidth, centre - controlHeight / 2, autoWidth, controlHeight, TRUE);
    right -= autoWidth + scale(4, dpi_);
    int box = scale(17, dpi_);
    MoveWindow(autoCheck_, right - box, centre - box / 2, box, box, TRUE);
    right -= box + margin * 2;
    int buttonWidth = std::max(textWidth(window_, font_, L"Calculate Sizes"), textWidth(window_, font_, L"Recalculate")) +
                      scale(32, dpi_);
    MoveWindow(calculateButton_, right - buttonWidth, centre - controlHeight / 2, buttonWidth, controlHeight, TRUE);
    right -= buttonWidth + margin;
    MoveWindow(pathBar_.handle(), x, centre - controlHeight / 2, std::max(scale(80, dpi_), right - x), controlHeight, TRUE);

    // Sidebar | splitter | table, between the toolbar row and the status line.
    int top = toolbarRect_.bottom + 1;
    int bottom = statusRect_.top - 1;
    int sidebarWidth = std::clamp(scale(settings_.sidebarWidth, dpi_), scale(kMinSidebar, dpi_),
                                  std::max(scale(kMinSidebar, dpi_), static_cast<int>(client.right) / 2));
    sidebar_.layout(RECT{0, top, sidebarWidth, bottom}, dpi_);
    splitterRect_ = RECT{sidebarWidth - scale(3, dpi_), top, sidebarWidth + scale(3, dpi_), bottom};
    int listLeft = sidebarWidth + 1;
    int infoHeight = IsWindowVisible(infoBar_) ? statusHeight + scale(4, dpi_) : 0;
    if (infoHeight) MoveWindow(infoBar_, listLeft + margin, top, client.right - listLeft - margin * 2, infoHeight, TRUE);
    listArea_ = RECT{listLeft, top + infoHeight, client.right, bottom};
    MoveWindow(fileList_.handle(), listArea_.left, listArea_.top, listArea_.right - listArea_.left,
               listArea_.bottom - listArea_.top, TRUE);
    InvalidateRect(window_, nullptr, FALSE);
}

void MainWindow::onDpiChanged(UINT dpi, const RECT* suggested) {
    UINT old = dpi_;
    dpi_ = dpi;
    destroyFonts();
    createFonts();
    applyFonts();
    fileList_.setDpi(dpi, old);
    SetWindowPos(window_, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                 suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
    layout();
}

// --- Painting ---------------------------------------------------------------------------

void MainWindow::paint(HDC dc) {
    const Palette& colors = palette();
    RECT client;
    GetClientRect(window_, &client);
    fillRect(dc, client, colors.window);
    // Lines under the toolbar row, above the status line and right of the sidebar.
    fillRect(dc, RECT{0, toolbarRect_.bottom, client.right, toolbarRect_.bottom + 1}, colors.border);
    fillRect(dc, RECT{0, statusRect_.top - 1, client.right, statusRect_.top}, colors.border);
    int sidebarRight = listArea_.left - 1;
    fillRect(dc, RECT{sidebarRight, toolbarRect_.bottom + 1, sidebarRight + 1, statusRect_.top - 1}, colors.border);

    SetBkMode(dc, TRANSPARENT);
    HGDIOBJ oldFont = SelectObject(dc, font_);
    int margin = scale(10, dpi_);
    std::wstring count = countText();
    RECT countRect = statusRect_;
    countRect.right -= margin + (IsZoomed(window_) ? 0 : GetSystemMetrics(SM_CXVSCROLL));
    SetTextColor(dc, colors.grayText);
    DrawTextW(dc, count.c_str(), -1, &countRect, DT_SINGLELINE | DT_VCENTER | DT_RIGHT | DT_NOPREFIX);
    RECT statusText = statusRect_;
    statusText.left += margin;
    statusText.right = countRect.right - textWidth(window_, font_, count) - margin * 2;
    std::wstring status = this->statusText();
    SetTextColor(dc, colors.text);
    DrawTextW(dc, status.c_str(), -1, &statusText, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS);

    // The size grip, in light mode (it doesn't come in dark).
    if (!IsZoomed(window_) && !darkModeEnabled()) {
        int grip = GetSystemMetrics(SM_CXVSCROLL);
        RECT gripRect{client.right - grip, client.bottom - grip, client.right, client.bottom};
        DrawFrameControl(dc, &gripRect, DFC_SCROLL, DFCS_SCROLLSIZEGRIP);
    }

    // The empty folder and error messages, where the table would be.
    std::wstring message = messageText();
    if (!message.empty()) {
        SelectObject(dc, messageFont_);
        SetTextColor(dc, colors.grayText);
        RECT area = listArea_;
        InflateRect(&area, -scale(40, dpi_), -scale(40, dpi_));
        RECT measure = area;
        DrawTextW(dc, message.c_str(), -1, &measure, DT_CALCRECT | DT_WORDBREAK | DT_CENTER | DT_NOPREFIX);
        int height = measure.bottom - measure.top;
        area.top = (listArea_.top + listArea_.bottom - height) / 2 - scale(20, dpi_);
        area.bottom = area.top + height;
        DrawTextW(dc, message.c_str(), -1, &area, DT_WORDBREAK | DT_CENTER | DT_NOPREFIX);
    }
    SelectObject(dc, oldFont);
}

// --- Messages ---------------------------------------------------------------------------

LRESULT MainWindow::handleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    LRESULT menuResult = 0;
    if (drawDarkMenuBar(message, wParam, lParam, menuResult)) return menuResult;

    switch (message) {
    case WM_CREATE:
        onCreate();
        return 0;
    case WM_SIZE:
        layout();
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
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paintStruct;
        HDC dc = BeginPaint(window_, &paintStruct);
        RECT client;
        GetClientRect(window_, &client);
        HDC memory = CreateCompatibleDC(dc);
        HBITMAP bitmap = CreateCompatibleBitmap(dc, std::max<LONG>(1, client.right), std::max<LONG>(1, client.bottom));
        HGDIOBJ old = SelectObject(memory, bitmap);
        paint(memory);
        BitBlt(dc, 0, 0, client.right, client.bottom, memory, 0, 0, SRCCOPY);
        SelectObject(memory, old);
        DeleteObject(bitmap);
        DeleteDC(memory);
        EndPaint(window_, &paintStruct);
        return 0;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        HDC dc = reinterpret_cast<HDC>(wParam);
        HWND control = reinterpret_cast<HWND>(lParam);
        SetTextColor(dc, control == infoBar_ || control == sidebar_.label() ? palette().grayText : palette().text);
        SetBkColor(dc, palette().window);
        return reinterpret_cast<LRESULT>(windowBrush());
    }
    case WM_COMMAND:
        onCommand(LOWORD(wParam), HIWORD(wParam), reinterpret_cast<HWND>(lParam));
        return 0;
    case WM_DRAWITEM: {
        auto* draw = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
        if (draw->hwndItem == sidebar_.bar()) {
            sidebar_.drawBar(*draw);
            return TRUE;
        }
        break;
    }
    case WM_NOTIFY: {
        auto* header = reinterpret_cast<NMHDR*>(lParam);
        LRESULT result = 0;
        if (fileList_.handleNotify(header, result)) return result;
        if (sidebar_.handleNotify(header, result)) return result;
        if (header->hwndFrom == fileList_.handle()) {
            if (header->code == LVN_ITEMACTIVATE) {
                auto* activate = reinterpret_cast<NMITEMACTIVATE*>(lParam);
                const auto& entries = fileList_.entries();
                if (activate->iItem >= 0 && static_cast<size_t>(activate->iItem) < entries.size()) {
                    Entry entry = entries[static_cast<size_t>(activate->iItem)];
                    openEntry(entry);
                }
                return 0;
            }
            if (header->code == LVN_KEYDOWN) {
                auto* key = reinterpret_cast<NMLVKEYDOWN*>(lParam);
                if (key->wVKey == VK_BACK) goBack();
                if (key->wVKey == 'C' && controlDown()) copySelectedPaths();
                if (key->wVKey == 'A' && controlDown()) ListView_SetItemState(fileList_.handle(), -1, LVIS_SELECTED, LVIS_SELECTED);
                return 0;
            }
            if (header->code == LVN_ITEMCHANGED) return 0;
        }
        if (header->hwndFrom == navToolbar_ && header->code == NM_CUSTOMDRAW) {
            auto* draw = reinterpret_cast<NMTBCUSTOMDRAW*>(lParam);
            if (draw->nmcd.dwDrawStage == CDDS_PREPAINT) {
                // A flat toolbar is transparent and asks this window to erase behind it,
                // which it doesn't (it paints double-buffered): fill the background here.
                RECT area;
                GetClientRect(navToolbar_, &area);
                fillRect(draw->nmcd.hdc, area, palette().window);
                return darkModeEnabled() ? CDRF_NOTIFYITEMDRAW : CDRF_DODEFAULT;
            }
            if (draw->nmcd.dwDrawStage == CDDS_ITEMPREPAINT && darkModeEnabled()) {
                const Palette& colors = palette();
                bool disabled = (draw->nmcd.uItemState & (CDIS_DISABLED | CDIS_GRAYED)) != 0;
                draw->clrText = disabled ? colors.border : colors.text;
                draw->clrHighlightHotTrack = colors.hover;
                draw->clrBtnFace = colors.window;
                draw->clrBtnHighlight = colors.pressed;
                return TBCDRF_USECDCOLORS | TBCDRF_HILITEHOTTRACK | TBCDRF_NOEDGES | TBCDRF_NOOFFSET;
            }
            return CDRF_DODEFAULT;
        }
        return 0;
    }
    case WM_CONTEXTMENU: {
        HWND source = reinterpret_cast<HWND>(wParam);
        if (source != fileList_.handle()) break;
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        showContextMenu(point, lParam == -1);
        return 0;
    }
    case WM_INITMENUPOPUP:
        updateMenu(reinterpret_cast<HMENU>(wParam));
        return 0;
    case WM_PATHBAR_NAVIGATE:
        openTyped(*reinterpret_cast<const std::wstring*>(lParam));
        return 0;
    case WM_SIDEBAR_NAVIGATE: {
        const auto& target = *reinterpret_cast<const std::wstring*>(lParam);
        if (target != path_) open(target);
        SetFocus(fileList_.handle());
        return 0;
    }
    case WM_LISTED:
        onListed(reinterpret_cast<ListingResult*>(lParam));
        return 0;
    case WM_TIMER:
        if (wParam == kPollTimer) poll();
        if (wParam == kDrivesTimer) {
            KillTimer(window_, kDrivesTimer);
            refreshDrives();
        }
        return 0;
    case WM_DEVICECHANGE:
        // A USB drive or card arrived or went: list the drives again once things settle.
        if (wParam == DBT_DEVICEARRIVAL || wParam == DBT_DEVICEREMOVECOMPLETE) SetTimer(window_, kDrivesTimer, 600, nullptr);
        return TRUE;
    case WM_ACTIVATEAPP:
        if (wParam) SetTimer(window_, kDrivesTimer, 300, nullptr);
        return 0;
    case WM_SETCURSOR: {
        POINT point;
        GetCursorPos(&point);
        ScreenToClient(window_, &point);
        if (reinterpret_cast<HWND>(wParam) == window_ && LOWORD(lParam) == HTCLIENT && PtInRect(&splitterRect_, point)) {
            SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
            return TRUE;
        }
        break;
    }
    case WM_LBUTTONDOWN: {
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (PtInRect(&splitterRect_, point)) {
            draggingSplitter_ = true;
            SetCapture(window_);
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (draggingSplitter_) {
            int x = GET_X_LPARAM(lParam);
            int width = MulDiv(x, USER_DEFAULT_SCREEN_DPI, static_cast<int>(dpi_));
            settings_.sidebarWidth = std::clamp(width, kMinSidebar, kMaxSidebar);
            layout();
            UpdateWindow(window_);
        }
        return 0;
    case WM_LBUTTONUP:
        if (draggingSplitter_) {
            draggingSplitter_ = false;
            ReleaseCapture();
        }
        return 0;
    case WM_CAPTURECHANGED:
        draggingSplitter_ = false;
        return 0;
    case WM_COPYDATA: {
        // Another copy was started with a folder: open it here.
        auto* data = reinterpret_cast<COPYDATASTRUCT*>(lParam);
        if (data->dwData == kOpenFolderCopyData && data->cbData >= sizeof(wchar_t)) {
            std::wstring folder(static_cast<const wchar_t*>(data->lpData), data->cbData / sizeof(wchar_t));
            while (!folder.empty() && folder.back() == L'\0') folder.pop_back();
            if (!folder.empty()) openTyped(folder);
        }
        return TRUE;
    }
    case WM_SETTINGCHANGE:
        if (lParam && wcscmp(reinterpret_cast<const wchar_t*>(lParam), L"ImmersiveColorSet") == 0) {
            refreshDarkMode();
            applyTheme();
        } else if (wParam == SPI_SETNONCLIENTMETRICS || wParam == SPI_SETHIGHCONTRAST) {
            refreshDarkMode();
            destroyFonts();
            createFonts();
            applyFonts();
            applyTheme();
            layout();
        }
        return 0;
    case WM_SYSCOLORCHANGE:
    case WM_THEMECHANGED:
        refreshDarkMode();
        applyTheme();
        return 0;
    case WM_QUERYENDSESSION:
        return TRUE;
    case WM_ENDSESSION:
        // Windows is logging off or shutting down: save now, there may be no WM_CLOSE.
        if (wParam) shutdown();
        return 0;
    case WM_CLOSE:
        shutdown();
        DestroyWindow(window_);
        return 0;
    case WM_DESTROY:
        stopPolling();
        destroyFonts();
        SendMessageW(navToolbar_, TB_SETIMAGELIST, 0, 0);
        SendMessageW(navToolbar_, TB_SETDISABLEDIMAGELIST, 0, 0);
        if (navImages_) ImageList_Destroy(navImages_);
        if (navDisabledImages_) ImageList_Destroy(navDisabledImages_);
        navImages_ = navDisabledImages_ = nullptr;
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

// --- Navigation -------------------------------------------------------------------------

void MainWindow::open(const std::wstring& target, bool record, const std::wstring& select) {
    if (record && !path_.empty() && target != path_) {
        back_.push_back(path_);
        forward_.clear();
    }
    ++listingToken_;
    loading_ = true;
    loadError_.clear();
    path_ = target;
    autoTriedFor_.clear();
    selectAfterListing_ = select;
    pathBar_.setPath(path_, rootLabel(path_));
    sidebar_.selectFor(path_);
    std::wstring title = (isRoot(path_) ? rootLabel(path_) : displayName(path_)) + L" \u2014 Disk Scout";
    SetWindowTextW(window_, title.c_str());

    auto* request = new ListingResult;
    request->window = window_;
    request->token = listingToken_;
    request->path = path_;
    request->cache = cache_;
    uintptr_t thread = _beginthreadex(nullptr, 0, listingThread, request, 0, nullptr);
    if (thread) {
        CloseHandle(reinterpret_cast<HANDLE>(thread));
    } else {
        // No thread: list here instead.
        listingThread(request);
    }
    updateControls();
}

void MainWindow::onListed(ListingResult* raw) {
    std::unique_ptr<ListingResult> result(raw);
    if (result->token != listingToken_ || result->path != path_) return;  // the user moved on
    loading_ = false;
    volumeTotal_ = result->volumeTotal;
    volumeFree_ = result->volumeFree;
    hasTotal_ = result->hasTotal;
    total_ = result->total;
    sidebar_.setVolume(volumeTotal_, volumeFree_);
    if (result->ok) {
        fileList_.setEntries(std::move(result->entries));
        settings_.lastPath = path_;
        if (!selectAfterListing_.empty()) fileList_.selectPath(selectAfterListing_);
    } else {
        fileList_.setEntries({});
        loadError_ = result->error == ERROR_ACCESS_DENIED
            ? L"Windows didn't allow Disk Scout to open this folder. Folders that need administrator rights can't be read."
            : errorMessage(result->error);
    }
    selectAfterListing_.clear();
    refreshJob();
    if (jobIsActive()) startPolling(); else maybeAutoScan();
    updateControls();
}

void MainWindow::openTyped(const std::wstring& text) {
    std::wstring path;
    if (!normalizePath(text, path)) {
        MessageBoxW(window_, (L"\"" + text + L"\" isn't a full path. Type a path such as C:\\Users.").c_str(),
                    L"Disk Scout", MB_OK | MB_ICONINFORMATION);
        return;
    }
    DWORD attributes = 0, tag = 0, error = 0;
    if (!itemInfo(path, attributes, tag, error)) {
        MessageBoxW(window_, (path + L"\n\n" + errorMessage(error)).c_str(), L"Disk Scout", MB_OK | MB_ICONWARNING);
        return;
    }
    if (isLink(attributes, tag)) {
        std::wstring target;
        if (resolveLink(path, target)) {
            openTyped(target);
        } else {
            MessageBoxW(window_, (path + L"\n\nThis link's target can't be opened.").c_str(), L"Disk Scout",
                        MB_OK | MB_ICONWARNING);
        }
        return;
    }
    if (!(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
        // A file: open its folder with the file selected.
        std::wstring parent;
        if (parentOf(path, parent)) open(parent, true, path);
        return;
    }
    if (path != path_) open(path); else reload();
    SetFocus(fileList_.handle());
}

void MainWindow::openEntry(const Entry& entry) {
    if (entry.kind == EntryKind::Folder) {
        open(entry.path);
    } else if (entry.kind == EntryKind::Link) {
        // Links aren't followed by calculations, but they can be opened: go where they point.
        std::wstring target;
        if (entry.attributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (resolveLink(entry.path, target)) {
                open(target);
            } else {
                MessageBoxW(window_, (entry.name + L"\n\nThis link's target can't be opened.").c_str(), L"Disk Scout",
                            MB_OK | MB_ICONWARNING);
            }
        } else {
            openWithDefaultApp(window_, entry.path);
        }
    } else {
        openWithDefaultApp(window_, entry.path);
    }
}

void MainWindow::goBack() {
    if (back_.empty()) return;
    std::wstring target = back_.back();
    back_.pop_back();
    forward_.push_back(path_);
    std::wstring previous = path_;
    open(target, false, previous);
}

void MainWindow::goForward() {
    if (forward_.empty()) return;
    std::wstring target = forward_.back();
    forward_.pop_back();
    back_.push_back(path_);
    open(target, false);
}

void MainWindow::goUp() {
    std::wstring parent;
    if (parentOf(path_, parent)) {
        std::wstring previous = path_;
        open(parent, true, previous);
    }
}

void MainWindow::reload() {
    const Entry* focus = fileList_.focused();
    open(path_, false, focus ? focus->path : L"");
}

void MainWindow::refreshDrives() {
    drives_ = drives();
    sidebar_.setLocations(home_, drives_);
    sidebar_.selectFor(path_);
}

std::wstring MainWindow::rootLabel(const std::wstring& path) const {
    std::wstring root = crumbs(path).front().path;
    for (const auto& drive : drives_) {
        if (CompareStringOrdinal(drive.path.c_str(), -1, root.c_str(), -1, TRUE) == CSTR_EQUAL) return drive.name;
    }
    return displayName(root);
}

// --- Calculating ------------------------------------------------------------------------

bool MainWindow::jobIsActive() const { return hasSnapshot_ && snapshot_.isActive(); }

bool MainWindow::jobCoversHere() const { return jobIsActive() && snapshot_.covers(path_); }

bool MainWindow::hasMissingSizes() const {
    FolderState state{path_, &fileList_.entries(), nullptr, settings_.autoCalculate, 0};
    return state.hasMissingSizes();
}

void MainWindow::scanButtonAction() {
    if (jobCoversHere()) cancelScan(); else startScan(!hasMissingSizes());
}

void MainWindow::startScan(bool force, const std::wstring& at) {
    std::wstring target = at.empty() ? path_ : at;
    if (job_ && job_->snapshot().isActive() && !force && job_->snapshot().covers(target)) {
        startPolling();
        return;
    }
    std::shared_ptr<ScanJob> previous = job_;
    if (previous) previous->cancel();
    job_ = std::make_shared<ScanJob>(target, settings_.depth, force);
    if (!ScanJob::start(job_, cache_, previous)) {
        job_->run(*cache_);  // no thread: run it here
    }
    refreshJob();
    startPolling();
    updateControls();
}

void MainWindow::cancelScan() {
    if (job_) job_->cancel();
    refreshJob();
    updateControls();
}

void MainWindow::maybeAutoScan() {
    if (!settings_.autoCalculate || loading_ || !loadError_.empty() || jobIsActive() || autoTriedFor_ == path_ ||
        !hasMissingSizes()) {
        return;
    }
    autoTriedFor_ = path_;
    startScan(false);
}

void MainWindow::startPolling() {
    if (polling_) return;
    polling_ = SetTimer(window_, kPollTimer, kPollMilliseconds, nullptr) != 0;
}

void MainWindow::stopPolling() {
    if (!polling_) return;
    KillTimer(window_, kPollTimer);
    polling_ = false;
}

void MainWindow::refreshJob() {
    hasSnapshot_ = job_ != nullptr;
    if (job_) snapshot_ = job_->snapshot();
}

void MainWindow::poll() {
    bool wasCovering = jobCoversHere();
    refreshJob();
    applyRememberedSizes();
    if (!jobIsActive()) {
        stopPolling();
        // A calculation of another folder just finished; now it's this folder's turn.
        if (!wasCovering) maybeAutoScan();
    }
    updateControls();
}

void MainWindow::applyRememberedSizes() {
    if (loading_) return;
    std::vector<Entry> updated = fileList_.entries();
    auto before = updated;
    refreshFolderSizes(path_, *cache_, updated);
    bool changed = false;
    for (size_t i = 0; i < updated.size() && !changed; ++i) {
        changed = updated[i].hasBytes != before[i].hasBytes || updated[i].bytes != before[i].bytes ||
                  updated[i].sizedAt != before[i].sizedAt;
    }
    if (changed) fileList_.updateEntries(updated);
    else fileList_.redraw();  // "Scanning…" moves from row to row
    Remembered total;
    hasTotal_ = cache_->get(path_, total);
    if (hasTotal_) total_ = total;
}

// --- Commands ---------------------------------------------------------------------------

std::vector<std::wstring> MainWindow::selectedPaths() const {
    std::vector<std::wstring> paths;
    for (const Entry* entry : fileList_.selection()) paths.push_back(entry->path);
    return paths;
}

void MainWindow::showSelectionInExplorer() {
    std::vector<std::wstring> paths = selectedPaths();
    if (paths.empty()) {
        // Nothing selected: show this folder in its parent.
        std::wstring parent;
        if (parentOf(path_, parent)) showInExplorer(window_, parent, {path_});
        else openWithDefaultApp(window_, path_);
        return;
    }
    showInExplorer(window_, path_, paths);
}

void MainWindow::copySelectedPaths() {
    std::vector<std::wstring> paths = selectedPaths();
    if (paths.empty()) paths.push_back(path_);
    std::wstring text;
    for (size_t i = 0; i < paths.size(); ++i) {
        if (i) text += L"\r\n";
        text += paths[i];
    }
    copyToClipboard(window_, text);
}

void MainWindow::setAutoCalculate(bool on) {
    settings_.autoCalculate = on;
    Button_SetCheck(autoCheck_, on ? BST_CHECKED : BST_UNCHECKED);
    settings_.saveTo(Settings::defaultFile());
    if (on) {
        autoTriedFor_.clear();
        maybeAutoScan();
    }
    updateControls();
}

void MainWindow::setDepth(int depth) {
    settings_.depth = std::clamp(depth, 1, kMaxDepth);
    SendMessageW(depthCombo_, CB_SETCURSEL, static_cast<WPARAM>(settings_.depth - 1), 0);
    settings_.saveTo(Settings::defaultFile());
}

void MainWindow::forgetSizes() {
    int answer = MessageBoxW(window_,
        L"Forget all remembered folder sizes?\n\nThey're calculated again when you next open a folder, "
        L"or when you select Calculate Sizes. The web version of Disk Scout on this PC shares them.",
        L"Forget Remembered Sizes", MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2);
    if (answer != IDOK) return;
    if (job_) job_->cancel();
    if (job_) job_->wait(3000);
    cache_->clear();
    autoTriedFor_.clear();
    reload();
}

void MainWindow::onCommand(int id, int code, HWND control) {
    if (control == fileList_.handle() && code == FileList::kSortChanged) {
        settings_.sortColumn = fileList_.sortColumn();
        settings_.sortAscending = fileList_.sortAscending();
        return;
    }
    if (id >= IDM_DRIVE_FIRST && id <= IDM_DRIVE_LAST) {
        size_t index = static_cast<size_t>(id - IDM_DRIVE_FIRST);
        if (index < drives_.size()) open(drives_[index].path);
        return;
    }
    switch (id) {
    case IDOK:  // Enter, through IsDialogMessage
        if (GetFocus() == fileList_.handle()) {
            const Entry* focus = fileList_.focused();
            if (focus) {
                Entry entry = *focus;
                openEntry(entry);
            }
        }
        break;
    case IDM_OPEN: {
        const Entry* focus = fileList_.focused();
        auto selection = fileList_.selection();
        if (!selection.empty()) focus = focus && std::find(selection.begin(), selection.end(), focus) != selection.end()
                                            ? focus : selection.front();
        if (focus) {
            Entry entry = *focus;
            openEntry(entry);
        }
        break;
    }
    case IDM_SHOW_IN_EXPLORER: showSelectionInExplorer(); break;
    case IDM_COPY_PATH: copySelectedPaths(); break;
    case IDM_EXIT: SendMessageW(window_, WM_CLOSE, 0, 0); break;
    case IDM_BACK: goBack(); break;
    case IDM_FORWARD: goForward(); break;
    case IDM_ENCLOSING_FOLDER: goUp(); break;
    case IDM_HOME: open(home_); break;
    case IDM_TYPE_PATH: pathBar_.startEditing(); break;
    case IDM_CHOOSE_FOLDER: {
        std::wstring chosen;
        if (chooseFolder(window_, path_, chosen)) openTyped(chosen);
        break;
    }
    case IDM_REFRESH: reload(); break;
    case IDM_CALCULATE: scanButtonAction(); break;
    case IDM_RECALCULATE_ALL: startScan(true); break;
    case IDM_CALCULATE_ITEM: {
        auto selection = fileList_.selection();
        if (selection.size() == 1 && selection.front()->kind == EntryKind::Folder) startScan(true, selection.front()->path);
        break;
    }
    case IDM_AUTO_CALCULATE: setAutoCalculate(!settings_.autoCalculate); break;
    case IDM_DEPTH_1: case IDM_DEPTH_2: case IDM_DEPTH_3: case IDM_DEPTH_4: case IDM_DEPTH_5: case IDM_DEPTH_6:
        setDepth(id - IDM_DEPTH_1 + 1);
        break;
    case IDM_FORGET_SIZES: forgetSizes(); break;
    case IDM_SHORTCUTS: showShortcutsDialog(window_); break;
    case IDM_ABOUT: showAboutDialog(window_); break;
    case IDC_CALCULATE_BUTTON:
        if (code == BN_CLICKED) scanButtonAction();
        break;
    case IDC_AUTO_CHECK:
        if (code == BN_CLICKED) setAutoCalculate(Button_GetCheck(autoCheck_) == BST_CHECKED);
        break;
    case IDC_AUTO_LABEL:
        if (code == STN_CLICKED || code == STN_DBLCLK) setAutoCalculate(!settings_.autoCalculate);
        break;
    case IDC_DEPTH_COMBO:
        if (code == CBN_SELCHANGE) setDepth(static_cast<int>(SendMessageW(depthCombo_, CB_GETCURSEL, 0, 0)) + 1);
        break;
    default:
        break;
    }
}

void MainWindow::updateMenu(HMENU menu) {
    auto enable = [&](int id, bool on) { EnableMenuItem(menu, static_cast<UINT>(id), MF_BYCOMMAND | (on ? MF_ENABLED : MF_GRAYED)); };
    std::wstring parent;
    enable(IDM_BACK, !back_.empty());
    enable(IDM_FORWARD, !forward_.empty());
    enable(IDM_ENCLOSING_FOLDER, parentOf(path_, parent));
    enable(IDM_OPEN, fileList_.focused() != nullptr || !fileList_.selection().empty());
    std::wstring calculate = jobCoversHere() ? L"&Stop Calculating\tCtrl+K"
                             : hasMissingSizes() ? L"&Calculate Sizes\tCtrl+K" : L"Re&calculate\tCtrl+K";
    ModifyMenuW(menu, IDM_CALCULATE, MF_BYCOMMAND | MF_STRING, IDM_CALCULATE, calculate.c_str());
    enable(IDM_CALCULATE, loadError_.empty());
    enable(IDM_RECALCULATE_ALL, loadError_.empty());
    CheckMenuItem(menu, IDM_AUTO_CALCULATE, MF_BYCOMMAND | (settings_.autoCalculate ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuRadioItem(menu, IDM_DEPTH_1, IDM_DEPTH_6, IDM_DEPTH_1 + settings_.depth - 1, MF_BYCOMMAND);

    // The Go menu lists the drives after Home.
    int homePosition = -1;
    for (int i = 0; i < GetMenuItemCount(menu); ++i) {
        if (GetMenuItemID(menu, i) == IDM_HOME) homePosition = i;
    }
    if (homePosition >= 0) {
        for (int i = GetMenuItemCount(menu) - 1; i >= 0; --i) {
            UINT itemId = GetMenuItemID(menu, i);
            if (itemId >= IDM_DRIVE_FIRST && itemId <= IDM_DRIVE_LAST) DeleteMenu(menu, static_cast<UINT>(i), MF_BYPOSITION);
        }
        for (size_t i = 0; i < drives_.size() && i <= IDM_DRIVE_LAST - IDM_DRIVE_FIRST; ++i) {
            std::wstring text = drives_[i].name;
            // "&" would underline the next letter.
            size_t amp = 0;
            while ((amp = text.find(L'&', amp)) != std::wstring::npos) {
                text.insert(amp, L"&");
                amp += 2;
            }
            InsertMenuW(menu, static_cast<UINT>(homePosition + 1 + static_cast<int>(i)), MF_BYPOSITION | MF_STRING,
                        IDM_DRIVE_FIRST + i, text.c_str());
        }
    }
}

void MainWindow::updateControls() {
    std::wstring parent;
    SendMessageW(navToolbar_, TB_ENABLEBUTTON, IDM_BACK, MAKELONG(!back_.empty(), 0));
    SendMessageW(navToolbar_, TB_ENABLEBUTTON, IDM_FORWARD, MAKELONG(!forward_.empty(), 0));
    SendMessageW(navToolbar_, TB_ENABLEBUTTON, IDM_ENCLOSING_FOLDER, MAKELONG(parentOf(path_, parent), 0));
    const wchar_t* label = jobCoversHere() ? L"Stop" : hasMissingSizes() ? L"Calculate Sizes" : L"Recalculate";
    wchar_t current[64] = {};
    GetWindowTextW(calculateButton_, current, 64);
    if (wcscmp(current, label) != 0) SetWindowTextW(calculateButton_, label);
    EnableWindow(calculateButton_, loadError_.empty());

    FolderState state{path_, &fileList_.entries(), hasSnapshot_ ? &snapshot_ : nullptr, settings_.autoCalculate, unixNow()};
    bool hint = state.showsAccessHint(!loadError_.empty() && loadError_.find(L"administrator") != std::wstring::npos);
    if ((IsWindowVisible(infoBar_) != FALSE) != hint) {
        ShowWindow(infoBar_, hint ? SW_SHOWNA : SW_HIDE);
        layout();
    }
    bool showList = loadError_.empty() && !(fileList_.entries().empty() && !loading_);
    if ((IsWindowVisible(fileList_.handle()) != FALSE) != showList) ShowWindow(fileList_.handle(), showList ? SW_SHOWNA : SW_HIDE);
    InvalidateRect(window_, &statusRect_, FALSE);
    if (!showList) InvalidateRect(window_, &listArea_, FALSE);
}

std::wstring MainWindow::statusText() const {
    if (loading_ && fileList_.entries().empty()) return L"";
    FolderState state{path_, &fileList_.entries(), hasSnapshot_ ? &snapshot_ : nullptr, settings_.autoCalculate, unixNow()};
    return state.statusText();
}

std::wstring MainWindow::countText() const {
    if (!loadError_.empty()) return L"";
    std::wstring text = plural(fileList_.entries().size(), L"item");
    if (hasTotal_) text += L" \u00B7 " + formatBytes(total_.bytes);
    return text;
}

std::wstring MainWindow::messageText() const {
    if (!loadError_.empty()) return loadError_;
    if (!loading_ && fileList_.entries().empty()) return L"This folder is empty.";
    return L"";
}

void MainWindow::showContextMenu(POINT screen, bool fromKeyboard) {
    auto selection = fileList_.selection();
    if (fromKeyboard) {
        const Entry* focus = fileList_.focused();
        int index = ListView_GetNextItem(fileList_.handle(), -1, LVNI_FOCUSED);
        RECT item{};
        if (index >= 0 && ListView_GetItemRect(fileList_.handle(), index, &item, LVIR_LABEL)) {
            screen = POINT{item.left + scale(16, dpi_), item.bottom};
        } else {
            screen = POINT{scale(16, dpi_), scale(16, dpi_)};
        }
        ClientToScreen(fileList_.handle(), &screen);
        (void)focus;
    }
    HMENU menu = CreatePopupMenu();
    bool any = !selection.empty();
    AppendMenuW(menu, MF_STRING | (any ? 0 : MF_GRAYED), IDM_OPEN, L"&Open");
    SetMenuDefaultItem(menu, IDM_OPEN, FALSE);
    if (selection.size() == 1 && selection.front()->kind == EntryKind::Folder) {
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        std::wstring name = selection.front()->name;
        size_t amp = 0;
        while ((amp = name.find(L'&', amp)) != std::wstring::npos) {
            name.insert(amp, L"&");
            amp += 2;
        }
        AppendMenuW(menu, MF_STRING, IDM_CALCULATE_ITEM, (L"&Calculate Size of \u201C" + name + L"\u201D").c_str());
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_SHOW_IN_EXPLORER, L"Show in &Explorer\tCtrl+E");
    AppendMenuW(menu, MF_STRING, IDM_COPY_PATH, selection.size() > 1 ? L"Copy &Paths\tCtrl+C" : L"Copy &Path\tCtrl+C");
    UINT flags = TPM_RETURNCMD | TPM_RIGHTBUTTON;
    if (GetSystemMetrics(SM_MENUDROPALIGNMENT)) flags |= TPM_RIGHTALIGN;
    int command = TrackPopupMenu(menu, flags, screen.x, screen.y, 0, window_, nullptr);
    DestroyMenu(menu);
    if (command) onCommand(command, 0, nullptr);
}

void MainWindow::shutdown() {
    if (shutDown_) return;
    shutDown_ = true;
    stopPolling();
    if (job_) {
        job_->cancel();
        job_->wait(3000);  // it saves the cache as it stops
    }
    cache_->save();
    rememberPlacement();
    settings_.sortColumn = fileList_.sortColumn();
    settings_.sortAscending = fileList_.sortAscending();
    if (!path_.empty() && loadError_.empty()) settings_.lastPath = path_;
    settings_.saveTo(Settings::defaultFile());
}

// --- Dark menu bar ----------------------------------------------------------------------

bool MainWindow::drawDarkMenuBar(UINT message, WPARAM wParam, LPARAM lParam, LRESULT& result) {
    if (!darkModeEnabled()) return false;
    const Palette& colors = palette();
    switch (message) {
    case WM_UAHDRAWMENU: {
        auto* menu = reinterpret_cast<UahMenu*>(lParam);
        MENUBARINFO info{};
        info.cbSize = sizeof(info);
        GetMenuBarInfo(window_, OBJID_MENU, 0, &info);
        RECT windowRect;
        GetWindowRect(window_, &windowRect);
        RECT bar = info.rcBar;
        OffsetRect(&bar, -windowRect.left, -windowRect.top);
        fillRect(menu->dc, bar, colors.window);
        result = TRUE;
        return true;
    }
    case WM_UAHDRAWMENUITEM: {
        auto* item = reinterpret_cast<UahDrawMenuItem*>(lParam);
        wchar_t text[256] = {};
        MENUITEMINFOW info{};
        info.cbSize = sizeof(info);
        info.fMask = MIIM_STRING;
        info.dwTypeData = text;
        info.cch = 255;
        GetMenuItemInfoW(item->menu.menu, static_cast<UINT>(item->item.position), TRUE, &info);
        UINT state = item->draw.itemState;
        COLORREF background = colors.window;
        if (state & (ODS_HOTLIGHT | ODS_SELECTED)) background = (state & ODS_SELECTED) ? colors.pressed : colors.hover;
        fillRect(item->draw.hDC, item->draw.rcItem, background);
        SetBkMode(item->draw.hDC, TRANSPARENT);
        SetTextColor(item->draw.hDC, (state & (ODS_INACTIVE | ODS_GRAYED | ODS_DISABLED)) ? colors.grayText : colors.text);
        UINT format = DT_CENTER | DT_SINGLELINE | DT_VCENTER;
        if (state & ODS_NOACCEL) format |= DT_HIDEPREFIX;
        RECT rect = item->draw.rcItem;
        DrawTextW(item->draw.hDC, text, -1, &rect, format);
        result = TRUE;
        return true;
    }
    case WM_NCPAINT:
    case WM_NCACTIVATE:
        result = DefWindowProcW(window_, message, wParam, lParam);
        drawMenuBarUnderline();
        return true;
    default:
        return false;
    }
}

void MainWindow::drawMenuBarUnderline() {
    // Windows draws a light line under the menu bar; paint over it.
    MENUBARINFO info{};
    info.cbSize = sizeof(info);
    if (!GetMenuBarInfo(window_, OBJID_MENU, 0, &info)) return;
    RECT client;
    GetClientRect(window_, &client);
    MapWindowPoints(window_, nullptr, reinterpret_cast<POINT*>(&client), 2);
    RECT windowRect;
    GetWindowRect(window_, &windowRect);
    OffsetRect(&client, -windowRect.left, -windowRect.top);
    RECT line = client;
    line.bottom = line.top;
    line.top--;
    HDC dc = GetWindowDC(window_);
    fillRect(dc, line, palette().window);
    ReleaseDC(window_, dc);
}

}  // namespace ds

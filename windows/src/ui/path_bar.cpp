#include "ui/path_bar.h"

#include <commctrl.h>

#include <algorithm>

#include "ui/dpi.h"
#include "ui/theme.h"

namespace ds {
namespace {

constexpr wchar_t kClassName[] = L"DiskScoutPathBar";
constexpr wchar_t kSeparator[] = L"›";  // ›
constexpr wchar_t kOverflow[] = L"…";   // …
constexpr int kNone = -2;
constexpr int kOverflowItem = -1;

int textWidth(HDC dc, const std::wstring& text) {
    SIZE size{};
    GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &size);
    return size.cx;
}

}  // namespace

bool PathBar::create(HWND parent, int id) {
    static bool registered = [] {
        WNDCLASSEXW windowClass{};
        windowClass.cbSize = sizeof(windowClass);
        windowClass.style = CS_HREDRAW | CS_VREDRAW;
        windowClass.lpfnWndProc = windowProc;
        windowClass.hInstance = GetModuleHandleW(nullptr);
        windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        windowClass.lpszClassName = kClassName;
        return RegisterClassExW(&windowClass) != 0;
    }();
    if (!registered) return false;
    window_ = CreateWindowExW(0, kClassName, L"Path", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, 0, 0, parent,
                              reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), this);
    return window_ != nullptr;
}

void PathBar::setPath(const std::wstring& path, const std::wstring& rootLabel) {
    path_ = path;
    rootLabel_ = rootLabel;
    items_.clear();
    auto chain = crumbs(path);
    for (size_t i = 0; i < chain.size(); ++i) {
        Item item;
        item.label = i == 0 && !rootLabel.empty() ? rootLabel : chain[i].name;
        item.path = chain[i].path;
        item.rect = RECT{};
        item.visible = true;
        items_.push_back(item);
    }
    hover_ = pressed_ = kNone;
    layout();
    InvalidateRect(window_, nullptr, TRUE);
    SetWindowTextW(window_, path.c_str());  // what screen readers read for the control
}

void PathBar::setFont(HFONT font, UINT dpi) {
    font_ = font;
    dpi_ = dpi;
    if (edit_) SendMessageW(edit_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    layout();
    InvalidateRect(window_, nullptr, TRUE);
}

void PathBar::applyTheme() {
    if (edit_) applyControlTheme(edit_, false);
    InvalidateRect(window_, nullptr, TRUE);
}

void PathBar::layout() {
    if (!window_) return;
    RECT client;
    GetClientRect(window_, &client);
    HDC dc = GetDC(window_);
    HGDIOBJ old = SelectObject(dc, font_);
    int padding = scale(8, dpi_);
    int separator = textWidth(dc, kSeparator) + scale(8, dpi_);
    int available = client.right - client.left - scale(4, dpi_);

    std::vector<int> widths;
    for (const auto& item : items_) widths.push_back(textWidth(dc, item.label) + padding * 2);
    int overflowWidth = textWidth(dc, kOverflow) + padding * 2 + separator;
    // Hide crumbs from the left until the rest fit; the last one always shows.
    size_t first = 0;
    auto widthFrom = [&](size_t start) {
        int total = start > 0 ? overflowWidth : 0;
        for (size_t i = start; i < items_.size(); ++i) total += widths[i] + (i + 1 < items_.size() ? separator : 0);
        return total;
    };
    while (first + 1 < items_.size() && widthFrom(first) > available) ++first;
    overflow_ = first > 0;
    overflowPath_ = overflow_ ? items_[first - 1].path : L"";

    int x = scale(2, dpi_);
    if (overflow_) {
        overflowRect_ = RECT{x, client.top + scale(2, dpi_), x + overflowWidth - separator, client.bottom - scale(2, dpi_)};
        x += overflowWidth;
    }
    for (size_t i = 0; i < items_.size(); ++i) {
        items_[i].visible = i >= first;
        if (!items_[i].visible) continue;
        int width = std::min(widths[i], std::max(0, static_cast<int>(client.right) - x - scale(2, dpi_)));
        items_[i].rect = RECT{x, client.top + scale(2, dpi_), x + width, client.bottom - scale(2, dpi_)};
        x += width + separator;
    }
    SelectObject(dc, old);
    ReleaseDC(window_, dc);
}

void PathBar::paint(HDC dc) {
    const Palette& colors = palette();
    RECT client;
    GetClientRect(window_, &client);
    HBRUSH background = CreateSolidBrush(colors.window);
    FillRect(dc, &client, background);
    DeleteObject(background);
    HPEN pen = CreatePen(PS_SOLID, 1, colors.border);
    HGDIOBJ oldPen = SelectObject(dc, pen);
    HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, client.left, client.top, client.right, client.bottom);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(pen);

    HGDIOBJ oldFont = SelectObject(dc, font_);
    SetBkMode(dc, TRANSPARENT);
    auto drawItem = [&](const RECT& rect, const std::wstring& label, int index, bool last) {
        if (hover_ == index || pressed_ == index) {
            HBRUSH highlight = CreateSolidBrush(pressed_ == index ? colors.pressed : colors.hover);
            FillRect(dc, &rect, highlight);
            DeleteObject(highlight);
        }
        SetTextColor(dc, colors.text);
        RECT text = rect;
        DrawTextW(dc, label.c_str(), -1, &text, DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
        if (!last) {
            RECT arrow{rect.right, rect.top, rect.right + scale(8, dpi_) + textWidth(dc, kSeparator), rect.bottom};
            SetTextColor(dc, colors.grayText);
            DrawTextW(dc, kSeparator, -1, &arrow, DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX);
        }
    };
    if (overflow_) drawItem(overflowRect_, kOverflow, kOverflowItem, false);
    for (size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].visible) drawItem(items_[i].rect, items_[i].label, static_cast<int>(i), i + 1 == items_.size());
    }
    SelectObject(dc, oldFont);
}

int PathBar::hitTest(POINT point) const {
    if (overflow_ && PtInRect(&overflowRect_, point)) return kOverflowItem;
    for (size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].visible && PtInRect(&items_[i].rect, point)) return static_cast<int>(i);
    }
    return kNone;
}

void PathBar::navigate(const std::wstring& path) {
    SendMessageW(GetParent(window_), WM_PATHBAR_NAVIGATE, 0, reinterpret_cast<LPARAM>(&path));
}

void PathBar::startEditing() {
    if (edit_) {
        SetFocus(edit_);
        return;
    }
    RECT client;
    GetClientRect(window_, &client);
    int inset = scale(3, dpi_);
    edit_ = CreateWindowExW(0, L"EDIT", path_.c_str(), WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, client.left + inset,
                            client.top + inset, client.right - client.left - inset * 2,
                            client.bottom - client.top - inset * 2, window_, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!edit_) return;
    SendMessageW(edit_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), FALSE);
    // Centre the text vertically by matching the edit's height to the font.
    TEXTMETRICW metrics{};
    HDC dc = GetDC(edit_);
    HGDIOBJ old = SelectObject(dc, font_);
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, old);
    ReleaseDC(edit_, dc);
    int height = metrics.tmHeight + scale(2, dpi_);
    SetWindowPos(edit_, nullptr, client.left + scale(6, dpi_), (client.bottom - height) / 2,
                 client.right - client.left - scale(12, dpi_), height, SWP_NOZORDER);
    applyControlTheme(edit_, false);
    SetWindowSubclass(edit_, editProc, 1, reinterpret_cast<DWORD_PTR>(this));
    SendMessageW(edit_, EM_SETSEL, 0, -1);
    SetFocus(edit_);
    InvalidateRect(window_, nullptr, TRUE);
}

void PathBar::finishEditing(bool go) {
    if (!edit_) return;
    HWND edit = edit_;
    edit_ = nullptr;  // first, so the focus change below doesn't come back here
    std::wstring text;
    if (go) {
        int length = GetWindowTextLengthW(edit);
        text.resize(static_cast<size_t>(length) + 1);
        GetWindowTextW(edit, &text[0], length + 1);
        text.resize(static_cast<size_t>(length));
    }
    bool hadFocus = GetFocus() == edit;
    DestroyWindow(edit);
    InvalidateRect(window_, nullptr, TRUE);
    if (hadFocus) SetFocus(GetParent(window_));
    if (go && !text.empty()) navigate(text);
}

LRESULT CALLBACK PathBar::editProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data) {
    auto* self = reinterpret_cast<PathBar*>(data);
    switch (message) {
    case WM_GETDLGCODE:
        return DLGC_WANTALLKEYS | DefSubclassProc(window, message, wParam, lParam);
    case WM_KEYDOWN:
        if (wParam == VK_RETURN) {
            self->finishEditing(true);
            return 0;
        }
        if (wParam == VK_ESCAPE) {
            self->finishEditing(false);
            return 0;
        }
        break;
    case WM_CHAR:
        if (wParam == VK_RETURN || wParam == VK_ESCAPE) return 0;  // no beep
        break;
    case WM_KILLFOCUS:
        if (self->edit_ == window) {
            LRESULT result = DefSubclassProc(window, message, wParam, lParam);
            PostMessageW(self->window_, WM_APP + 1, 0, 0);  // finish after the focus has moved
            return result;
        }
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(window, editProc, 1);
        break;
    default:
        break;
    }
    return DefSubclassProc(window, message, wParam, lParam);
}

LRESULT CALLBACK PathBar::windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    PathBar* self = nullptr;
    if (message == WM_NCCREATE) {
        self = static_cast<PathBar*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<PathBar*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    }
    if (!self) return DefWindowProcW(window, message, wParam, lParam);
    return self->handle(message, wParam, lParam);
}

LRESULT PathBar::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_SIZE:
        layout();
        if (edit_) finishEditing(false);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paintStruct;
        HDC dc = BeginPaint(window_, &paintStruct);
        RECT client;
        GetClientRect(window_, &client);
        // Draw off-screen so hovering doesn't flicker.
        HDC memory = CreateCompatibleDC(dc);
        HBITMAP bitmap = CreateCompatibleBitmap(dc, client.right, client.bottom);
        HGDIOBJ old = SelectObject(memory, bitmap);
        paint(memory);
        BitBlt(dc, 0, 0, client.right, client.bottom, memory, 0, 0, SRCCOPY);
        SelectObject(memory, old);
        DeleteObject(bitmap);
        DeleteDC(memory);
        EndPaint(window_, &paintStruct);
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT point{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
        int hit = hitTest(point);
        if (hit != hover_) {
            hover_ = hit;
            InvalidateRect(window_, nullptr, FALSE);
        }
        if (!tracking_) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window_, 0};
            tracking_ = TrackMouseEvent(&track) != 0;
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        tracking_ = false;
        hover_ = kNone;
        InvalidateRect(window_, nullptr, FALSE);
        return 0;
    case WM_LBUTTONDOWN: {
        POINT point{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
        pressed_ = hitTest(point);
        if (pressed_ == kNone) {
            startEditing();
            return 0;
        }
        SetCapture(window_);
        InvalidateRect(window_, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONUP: {
        if (GetCapture() == window_) ReleaseCapture();
        POINT point{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
        int hit = hitTest(point);
        int pressed = pressed_;
        pressed_ = kNone;
        InvalidateRect(window_, nullptr, FALSE);
        if (hit == pressed && hit != kNone) {
            navigate(hit == kOverflowItem ? overflowPath_ : items_[static_cast<size_t>(hit)].path);
        }
        return 0;
    }
    case WM_APP + 1:
        if (edit_ && GetFocus() != edit_) finishEditing(false);
        return 0;
    case WM_CTLCOLOREDIT: {
        HDC dc = reinterpret_cast<HDC>(wParam);
        SetTextColor(dc, palette().text);
        SetBkColor(dc, palette().window);
        return reinterpret_cast<LRESULT>(windowBrush());
    }
    default:
        return DefWindowProcW(window_, message, wParam, lParam);
    }
}

}  // namespace ds

#include "ui/sidebar.h"

#include <shlwapi.h>

#include "core/format.h"
#include "ui/dpi.h"
#include "ui/shell.h"
#include "ui/theme.h"

namespace ds {
namespace {

// Case-insensitive "is `path` inside `base` (or equal to it)". CompareStringOrdinal
// (Vista and later) is the right comparison for paths.
bool isWithin(const std::wstring& path, const std::wstring& base) {
    if (base.empty() || path.size() < base.size()) return false;
    if (CompareStringOrdinal(path.c_str(), static_cast<int>(base.size()), base.c_str(), static_cast<int>(base.size()),
                             TRUE) != CSTR_EQUAL) {
        return false;
    }
    if (path.size() == base.size()) return true;
    return base.back() == L'\\' || path[base.size()] == L'\\';
}

}  // namespace

bool Sidebar::create(HWND parent, int treeId, int barId, int labelId) {
    HINSTANCE instance = GetModuleHandleW(nullptr);
    tree_ = CreateWindowExW(0, WC_TREEVIEWW, L"Locations",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS | TVS_SHOWSELALWAYS | TVS_FULLROWSELECT | TVS_NOHSCROLL |
            TVS_TRACKSELECT,
        0, 0, 0, 0, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(treeId)), instance, nullptr);
    label_ = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 0, 0, 0, 0, parent,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(labelId)), instance, nullptr);
    // Drawn by the window (WM_DRAWITEM, drawBar), so it can follow dark mode; a progress
    // bar control can't.
    bar_ = CreateWindowExW(0, L"STATIC", L"Space used", WS_CHILD | SS_OWNERDRAW, 0, 0, 0, 0, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(barId)), instance, nullptr);
    if (!tree_ || !label_ || !bar_) return false;
    TreeView_SetExtendedStyle(tree_, TVS_EX_DOUBLEBUFFER, TVS_EX_DOUBLEBUFFER);
    TreeView_SetImageList(tree_, systemImageList(), TVSIL_NORMAL);
    applyTheme();
    return true;
}

void Sidebar::setLocations(const std::wstring& home, const std::vector<Drive>& drives) {
    bool same = home == home_ && drives.size() == drives_.size();
    for (size_t i = 0; same && i < drives.size(); ++i) {
        same = drives[i].path == drives_[i].path && drives[i].name == drives_[i].name;
    }
    if (same && TreeView_GetCount(tree_) > 0) return;
    home_ = home;
    drives_ = drives;
    selecting_ = true;
    TreeView_DeleteAllItems(tree_);
    paths_.clear();
    auto add = [&](HTREEITEM parent, const std::wstring& text, const std::wstring& path) {
        TVINSERTSTRUCTW insert{};
        insert.hParent = parent;
        insert.hInsertAfter = TVI_LAST;
        insert.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_IMAGE | TVIF_SELECTEDIMAGE | TVIF_STATE;
        insert.item.pszText = const_cast<wchar_t*>(text.c_str());
        if (path.empty()) {
            insert.item.lParam = 0;
            insert.item.iImage = insert.item.iSelectedImage = I_IMAGENONE;
            insert.item.state = insert.item.stateMask = TVIS_EXPANDED;
        } else {
            paths_.push_back(path);
            insert.item.lParam = static_cast<LPARAM>(paths_.size());
            insert.item.iImage = insert.item.iSelectedImage = iconIndexForPath(path);
        }
        return TreeView_InsertItem(tree_, &insert);
    };
    HTREEITEM locations = add(TVI_ROOT, L"Locations", L"");
    add(locations, L"Home", home);
    TreeView_Expand(tree_, locations, TVE_EXPAND);
    if (!drives.empty()) {
        HTREEITEM drivesItem = add(TVI_ROOT, L"Drives", L"");
        for (const auto& drive : drives) add(drivesItem, drive.name, drive.path);
        TreeView_Expand(tree_, drivesItem, TVE_EXPAND);
    }
    selecting_ = false;
}

void Sidebar::selectFor(const std::wstring& path) {
    // Home wins over its drive; otherwise the drive the folder is on.
    size_t best = 0;
    size_t bestLength = 0;
    for (size_t i = 0; i < paths_.size(); ++i) {
        if (isWithin(path, paths_[i]) && paths_[i].size() > bestLength) {
            best = i + 1;
            bestLength = paths_[i].size();
        }
    }
    selecting_ = true;
    HTREEITEM target = nullptr;
    for (HTREEITEM group = TreeView_GetRoot(tree_); group && !target; group = TreeView_GetNextSibling(tree_, group)) {
        for (HTREEITEM item = TreeView_GetChild(tree_, group); item; item = TreeView_GetNextSibling(tree_, item)) {
            TVITEMW data{};
            data.mask = TVIF_PARAM;
            data.hItem = item;
            TreeView_GetItem(tree_, &data);
            if (best && static_cast<size_t>(data.lParam) == best) {
                target = item;
                break;
            }
        }
    }
    TreeView_SelectItem(tree_, target);
    selecting_ = false;
}

void Sidebar::setVolume(uint64_t total, uint64_t free) {
    hasVolume_ = total > 0;
    ShowWindow(label_, hasVolume_ ? SW_SHOWNA : SW_HIDE);
    ShowWindow(bar_, hasVolume_ ? SW_SHOWNA : SW_HIDE);
    if (!hasVolume_) return;
    std::wstring text = formatBytes(static_cast<int64_t>(free)) + L" free of " + formatBytes(static_cast<int64_t>(total));
    SetWindowTextW(label_, text.c_str());
    usedPerMille_ = static_cast<int>((total - free) * 1000 / total);
    SetWindowTextW(bar_, (L"Space used: " + std::to_wstring(usedPerMille_ / 10) + L"%").c_str());
    InvalidateRect(bar_, nullptr, FALSE);
}

void Sidebar::drawBar(const DRAWITEMSTRUCT& draw) {
    const Palette& colors = palette();
    RECT rect = draw.rcItem;
    HBRUSH track = CreateSolidBrush(colors.barTrack);
    FillRect(draw.hDC, &rect, track);
    DeleteObject(track);
    RECT used = rect;
    used.right = rect.left + static_cast<int>((rect.right - rect.left) * static_cast<long long>(usedPerMille_) / 1000);
    // Red when the drive is nearly full, as Explorer shows it.
    HBRUSH fill = CreateSolidBrush(usedPerMille_ > 900 ? RGB(218, 38, 38) : colors.bar);
    FillRect(draw.hDC, &used, fill);
    DeleteObject(fill);
}

void Sidebar::layout(const RECT& area, UINT dpi) {
    int padding = scale(10, dpi);
    int barHeight = scale(6, dpi);
    TEXTMETRICW metrics{};
    HDC dc = GetDC(label_);
    HGDIOBJ old = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(label_, WM_GETFONT, 0, 0)));
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, old);
    ReleaseDC(label_, dc);
    int labelHeight = metrics.tmHeight + scale(2, dpi);
    // The footer keeps its space even while there's no drive to show, so the tree doesn't jump.
    int footer = padding + labelHeight + scale(4, dpi) + barHeight + padding;
    int treeBottom = area.bottom - footer;
    MoveWindow(tree_, area.left, area.top, area.right - area.left, treeBottom - area.top, TRUE);
    int y = treeBottom + padding;
    MoveWindow(label_, area.left + padding, y, area.right - area.left - padding * 2, labelHeight, TRUE);
    y += labelHeight + scale(4, dpi);
    MoveWindow(bar_, area.left + padding, y, area.right - area.left - padding * 2, barHeight, TRUE);
}

void Sidebar::setFont(HFONT font, HFONT headerFont) {
    headerFont_ = headerFont;
    SendMessageW(tree_, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    SendMessageW(label_, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    // Taller rows, as in Explorer's navigation pane.
    TEXTMETRICW metrics{};
    HDC dc = GetDC(tree_);
    HGDIOBJ old = SelectObject(dc, font);
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, old);
    ReleaseDC(tree_, dc);
    TreeView_SetItemHeight(tree_, metrics.tmHeight + metrics.tmHeight / 2 + 2);
}

void Sidebar::applyTheme() {
    applyControlTheme(tree_, true);
    const Palette& colors = palette();
    TreeView_SetBkColor(tree_, colors.window);
    TreeView_SetTextColor(tree_, colors.text);
    InvalidateRect(tree_, nullptr, TRUE);
    InvalidateRect(bar_, nullptr, FALSE);
}

std::wstring Sidebar::pathOf(HTREEITEM item) const {
    if (!item) return L"";
    TVITEMW data{};
    data.mask = TVIF_PARAM;
    data.hItem = item;
    if (!TreeView_GetItem(tree_, &data) || data.lParam <= 0) return L"";
    size_t index = static_cast<size_t>(data.lParam) - 1;
    return index < paths_.size() ? paths_[index] : L"";
}

void Sidebar::navigateTo(HTREEITEM item) {
    std::wstring path = pathOf(item);
    if (!path.empty()) SendMessageW(GetParent(tree_), WM_SIDEBAR_NAVIGATE, 0, reinterpret_cast<LPARAM>(&path));
}

bool Sidebar::handleNotify(NMHDR* header, LRESULT& result) {
    if (header->hwndFrom != tree_) return false;
    switch (header->code) {
    case TVN_SELCHANGINGW: {
        auto* change = reinterpret_cast<NMTREEVIEWW*>(header);
        // Headings can't be selected.
        result = change->itemNew.hItem && change->itemNew.lParam == 0 && !selecting_ ? TRUE : FALSE;
        return true;
    }
    case TVN_SELCHANGEDW: {
        auto* change = reinterpret_cast<NMTREEVIEWW*>(header);
        if (!selecting_ && change->action == TVC_BYKEYBOARD) navigateTo(change->itemNew.hItem);
        result = 0;
        return true;
    }
    case NM_CLICK: {
        TVHITTESTINFO hit{};
        GetCursorPos(&hit.pt);
        ScreenToClient(tree_, &hit.pt);
        HTREEITEM item = TreeView_HitTest(tree_, &hit);
        if (item && (hit.flags & TVHT_ONITEM || hit.flags & TVHT_ONITEMRIGHT || hit.flags & TVHT_ONITEMINDENT)) {
            navigateTo(item);
        }
        result = 0;
        return true;
    }
    case TVN_ITEMEXPANDINGW:
        // The groups stay open.
        result = reinterpret_cast<NMTREEVIEWW*>(header)->action == TVE_COLLAPSE ? TRUE : FALSE;
        return true;
    case NM_CUSTOMDRAW: {
        auto* draw = reinterpret_cast<NMTVCUSTOMDRAW*>(header);
        if (draw->nmcd.dwDrawStage == CDDS_PREPAINT) {
            result = CDRF_NOTIFYITEMDRAW;
        } else if (draw->nmcd.dwDrawStage == CDDS_ITEMPREPAINT && draw->nmcd.lItemlParam == 0) {
            draw->clrText = palette().grayText;
            if (headerFont_) SelectObject(draw->nmcd.hdc, headerFont_);
            result = CDRF_NEWFONT;
        } else {
            result = CDRF_DODEFAULT;
        }
        return true;
    }
    default:
        return false;
    }
}

}  // namespace ds

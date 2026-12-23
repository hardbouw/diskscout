#include "ui/file_list.h"

#include <shlwapi.h>

#include <algorithm>
#include <cstdio>
#include <unordered_set>

#include "ui/dpi.h"
#include "ui/shell.h"
#include "ui/theme.h"

namespace ds {
namespace {

struct Column {
    const wchar_t* title;
    int width;  // at 96 DPI
    int format;
};

const Column kColumns[] = {
    {L"Name", 340, LVCFMT_LEFT},
    {L"Size", 110, LVCFMT_RIGHT},
    {L"% of Folder", 150, LVCFMT_LEFT},
    {L"Modified", 150, LVCFMT_LEFT},
};

int kindRank(const Entry& e) { return e.kind == EntryKind::Folder ? 0 : e.kind == EntryKind::File ? 1 : 2; }

int64_t sortBytes(const Entry& e) { return e.hasBytes && e.kind != EntryKind::Link ? e.bytes : -1; }

// The header draws its text in the dark palette (the ListView doesn't pass the header's
// custom-draw notifications on, so they're caught here).
LRESULT CALLBACK listSubclass(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR) {
    if (message == WM_NOTIFY) {
        auto* header = reinterpret_cast<NMHDR*>(lParam);
        if (header->code == NM_CUSTOMDRAW && header->hwndFrom == ListView_GetHeader(window) && darkModeEnabled()) {
            auto* draw = reinterpret_cast<NMCUSTOMDRAW*>(lParam);
            if (draw->dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
            if (draw->dwDrawStage == CDDS_ITEMPREPAINT) {
                SetTextColor(draw->hdc, palette().text);
                return CDRF_DODEFAULT;
            }
        }
    }
    return DefSubclassProc(window, message, wParam, lParam);
}

}  // namespace

bool FileList::create(HWND parent, int id, UINT dpi) {
    dpi_ = dpi;
    list_ = CreateWindowExW(0, WC_LISTVIEWW, L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS | LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS |
            LVS_SHAREIMAGELISTS,
        0, 0, 0, 0, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    if (!list_) return false;
    ListView_SetExtendedListViewStyle(list_, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP |
                                                 LVS_EX_HEADERDRAGDROP);
    ListView_SetImageList(list_, systemImageList(), LVSIL_SMALL);
    ListView_SetCallbackMask(list_, LVIS_OVERLAYMASK);
    SetWindowSubclass(list_, listSubclass, 1, 0);
    for (int i = 0; i < 4; ++i) {
        LVCOLUMNW column{};
        column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT | LVCF_SUBITEM;
        column.pszText = const_cast<wchar_t*>(kColumns[i].title);
        column.cx = scale(kColumns[i].width, dpi);
        column.fmt = kColumns[i].format;
        column.iSubItem = i;
        ListView_InsertColumn(list_, i, &column);
    }
    applyTheme();
    updateHeaderArrows();
    return true;
}

void FileList::applyTheme() {
    applyControlTheme(list_, true);
    applyControlTheme(ListView_GetHeader(list_), false);
    const Palette& colors = palette();
    ListView_SetBkColor(list_, colors.window);
    ListView_SetTextBkColor(list_, colors.window);
    ListView_SetTextColor(list_, colors.text);
    InvalidateRect(list_, nullptr, TRUE);
}

void FileList::setDpi(UINT dpi, UINT oldDpi) {
    for (int i = 0; i < 4; ++i) {
        int width = ListView_GetColumnWidth(list_, i);
        ListView_SetColumnWidth(list_, i, MulDiv(width, static_cast<int>(dpi), static_cast<int>(oldDpi)));
    }
    dpi_ = dpi;
}

void FileList::setEntries(std::vector<Entry> entries) {
    entries_ = std::move(entries);
    sortEntries();
    total_ = folderTotal();
    ListView_SetItemState(list_, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_SetItemCountEx(list_, static_cast<int>(entries_.size()), 0);
    if (!entries_.empty()) {
        ListView_SetItemState(list_, 0, LVIS_FOCUSED, LVIS_FOCUSED);
        ListView_EnsureVisible(list_, 0, FALSE);
    }
    InvalidateRect(list_, nullptr, TRUE);
}

void FileList::updateEntries(const std::vector<Entry>& entries) {
    std::set<std::wstring> selected;
    for (const Entry* entry : selection()) selected.insert(entry->path);
    const Entry* focus = focused();
    std::wstring focusedPath = focus ? focus->path : L"";
    entries_ = entries;
    sortEntries();
    total_ = folderTotal();
    ListView_SetItemCountEx(list_, static_cast<int>(entries_.size()), LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
    reselect(selected, focusedPath);
    InvalidateRect(list_, nullptr, FALSE);
}

void FileList::setSort(SortColumn column, bool ascending) {
    std::set<std::wstring> selected;
    for (const Entry* entry : selection()) selected.insert(entry->path);
    const Entry* focus = focused();
    std::wstring focusedPath = focus ? focus->path : L"";
    sortColumn_ = column;
    sortAscending_ = ascending;
    sortEntries();
    updateHeaderArrows();
    reselect(selected, focusedPath);
    InvalidateRect(list_, nullptr, FALSE);
}

void FileList::sortEntries() {
    const SortColumn column = sortColumn_;
    const bool ascending = sortAscending_;
    auto byName = [](const Entry& a, const Entry& b) { return StrCmpLogicalW(a.name.c_str(), b.name.c_str()) < 0; };
    std::stable_sort(entries_.begin(), entries_.end(), [&](const Entry& a, const Entry& b) {
        switch (column) {
        case SortColumn::Name: {
            // Folders first, as in Explorer.
            if (kindRank(a) != kindRank(b)) return ascending ? kindRank(a) < kindRank(b) : kindRank(a) > kindRank(b);
            int order = StrCmpLogicalW(a.name.c_str(), b.name.c_str());
            return ascending ? order < 0 : order > 0;
        }
        case SortColumn::Size:
        case SortColumn::Percent: {
            int64_t x = sortBytes(a), y = sortBytes(b);
            if (x != y) return ascending ? x < y : x > y;
            return byName(a, b);
        }
        case SortColumn::Modified:
            if (a.modified != b.modified) return ascending ? a.modified < b.modified : a.modified > b.modified;
            return byName(a, b);
        }
        return false;
    });
}

void FileList::updateHeaderArrows() {
    HWND header = ListView_GetHeader(list_);
    for (int i = 0; i < 4; ++i) {
        HDITEMW item{};
        item.mask = HDI_FORMAT;
        Header_GetItem(header, i, &item);
        item.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
        if (i == static_cast<int>(sortColumn_)) item.fmt |= sortAscending_ ? HDF_SORTUP : HDF_SORTDOWN;
        Header_SetItem(header, i, &item);
    }
}

void FileList::reselect(const std::set<std::wstring>& paths, const std::wstring& focusedPath) {
    ListView_SetItemState(list_, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    for (size_t i = 0; i < entries_.size(); ++i) {
        UINT state = 0;
        if (paths.count(entries_[i].path)) state |= LVIS_SELECTED;
        if (!focusedPath.empty() && entries_[i].path == focusedPath) state |= LVIS_FOCUSED;
        if (state) ListView_SetItemState(list_, static_cast<int>(i), state, state);
    }
}

std::vector<const Entry*> FileList::selection() const {
    std::vector<const Entry*> result;
    int index = -1;
    while ((index = ListView_GetNextItem(list_, index, LVNI_SELECTED)) >= 0) {
        if (static_cast<size_t>(index) < entries_.size()) result.push_back(&entries_[static_cast<size_t>(index)]);
    }
    return result;
}

const Entry* FileList::focused() const {
    int index = ListView_GetNextItem(list_, -1, LVNI_FOCUSED);
    return index >= 0 && static_cast<size_t>(index) < entries_.size() ? &entries_[static_cast<size_t>(index)] : nullptr;
}

void FileList::selectPath(const std::wstring& path) {
    for (size_t i = 0; i < entries_.size(); ++i) {
        if (entries_[i].path != path) continue;
        int index = static_cast<int>(i);
        ListView_SetItemState(list_, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_SetItemState(list_, index, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(list_, index, FALSE);
        return;
    }
}

void FileList::redraw() { InvalidateRect(list_, nullptr, FALSE); }

int64_t FileList::folderTotal() const {
    int64_t total = 0;
    for (const auto& e : entries_) total += std::max<int64_t>(0, sortBytes(e));
    return total;
}

bool FileList::handleNotify(NMHDR* header, LRESULT& result) {
    if (header->hwndFrom != list_) return false;
    switch (header->code) {
    case LVN_GETDISPINFOW: {
        auto* info = reinterpret_cast<NMLVDISPINFOW*>(header);
        LVITEMW& item = info->item;
        if (item.iItem < 0 || static_cast<size_t>(item.iItem) >= entries_.size()) return true;
        const Entry& entry = entries_[static_cast<size_t>(item.iItem)];
        if (item.mask & LVIF_TEXT) {
            switch (item.iSubItem) {
            case 0: textBuffer_ = entry.name; break;
            case 1: textBuffer_ = sizeLabel_ ? sizeLabel_(entry) : L""; break;
            case 2: {
                int64_t bytes = sortBytes(entry);
                textBuffer_.clear();
                if (bytes >= 0 && total_ > 0) {
                    wchar_t text[32];
                    swprintf_s(text, L"%.1f %%", static_cast<double>(bytes) * 100.0 / static_cast<double>(total_));
                    textBuffer_ = text;
                }
                break;
            }
            case 3: textBuffer_ = entry.modified > 0 ? formatModified(entry.modified) : L""; break;
            default: textBuffer_.clear();
            }
            if (item.cchTextMax > 0) {
                wcsncpy_s(item.pszText, static_cast<size_t>(item.cchTextMax), textBuffer_.c_str(), _TRUNCATE);
            }
        }
        if ((item.mask & LVIF_IMAGE) && item.iSubItem == 0) item.iImage = iconIndexFor(entry);
        if (item.mask & LVIF_STATE) {
            item.state = 0;
            if (entry.kind == EntryKind::Link && linkOverlayIndex() > 0) {
                item.state = INDEXTOOVERLAYMASK(static_cast<UINT>(linkOverlayIndex()));
                item.stateMask |= LVIS_OVERLAYMASK;
            }
        }
        result = 0;
        return true;
    }
    case LVN_ODFINDITEMW: {
        // Typing a name jumps to it.
        auto* find = reinterpret_cast<NMLVFINDITEMW*>(header);
        result = -1;
        if (!(find->lvfi.flags & (LVFI_STRING | LVFI_PARTIAL)) || !find->lvfi.psz) return true;
        size_t length = wcslen(find->lvfi.psz);
        int count = static_cast<int>(entries_.size());
        for (int step = 0; step < count; ++step) {
            int index = (find->iStart + step) % count;
            const std::wstring& name = entries_[static_cast<size_t>(index)].name;
            if (name.size() >= length && _wcsnicmp(name.c_str(), find->lvfi.psz, length) == 0) {
                result = index;
                break;
            }
        }
        return true;
    }
    case LVN_COLUMNCLICK: {
        auto* click = reinterpret_cast<NMLISTVIEW*>(header);
        auto column = static_cast<SortColumn>(click->iSubItem);
        // Names start A to Z; sizes and dates start with the largest and newest.
        bool ascending = column == sortColumn_ ? !sortAscending_ : column == SortColumn::Name;
        setSort(column, ascending);
        result = 0;
        // The window saves the new order.
        SendMessageW(GetParent(list_), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(list_), kSortChanged),
                     reinterpret_cast<LPARAM>(list_));
        return true;
    }
    case NM_CUSTOMDRAW:
        result = customDraw(reinterpret_cast<NMLVCUSTOMDRAW*>(header));
        return true;
    default:
        return false;
    }
}

LRESULT FileList::customDraw(NMLVCUSTOMDRAW* draw) {
    switch (draw->nmcd.dwDrawStage) {
    case CDDS_PREPAINT:
        return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT: {
        size_t index = static_cast<size_t>(draw->nmcd.dwItemSpec);
        if (index < entries_.size() && entries_[index].kind == EntryKind::Folder && !entries_[index].hasBytes) {
            // Folders without a size yet are greyed, like "Not calculated".
            draw->clrText = palette().grayText;
        }
        return CDRF_NOTIFYSUBITEMDRAW;
    }
    case CDDS_ITEMPREPAINT | CDDS_SUBITEM: {
        size_t index = static_cast<size_t>(draw->nmcd.dwItemSpec);
        if (draw->iSubItem != 2 || index >= entries_.size()) return CDRF_DODEFAULT;
        const Entry& entry = entries_[index];
        int64_t bytes = sortBytes(entry);
        if (bytes < 0 || total_ <= 0) return CDRF_DODEFAULT;
        RECT cell{};
        ListView_GetSubItemRect(list_, static_cast<int>(index), 2, LVIR_BOUNDS, &cell);
        HDC dc = draw->nmcd.hdc;
        const Palette& colors = palette();
        int padding = scale(6, dpi_);
        int barWidth = std::max(0, static_cast<int>((cell.right - cell.left) * 55 / 100) - padding);
        int barHeight = scale(6, dpi_);
        RECT track{cell.left + padding, (cell.top + cell.bottom - barHeight) / 2, 0, 0};
        track.right = track.left + barWidth;
        track.bottom = track.top + barHeight;
        HBRUSH trackBrush = CreateSolidBrush(colors.barTrack);
        FillRect(dc, &track, trackBrush);
        DeleteObject(trackBrush);
        double share = static_cast<double>(bytes) / static_cast<double>(total_);
        RECT fill = track;
        fill.right = track.left + static_cast<int>(barWidth * share + 0.5);
        if (fill.right > fill.left) {
            HBRUSH fillBrush = CreateSolidBrush(colors.bar);
            FillRect(dc, &fill, fillBrush);
            DeleteObject(fillBrush);
        }
        wchar_t text[32];
        swprintf_s(text, L"%.1f %%", share * 100.0);
        RECT label = cell;
        label.left = track.right + padding;
        label.right -= padding;
        SetBkMode(dc, TRANSPARENT);
        // The Explorer theme highlights rows with a light tint, so normal text stays readable.
        SetTextColor(dc, colors.text);
        DrawTextW(dc, text, -1, &label, DT_SINGLELINE | DT_VCENTER | DT_RIGHT | DT_NOPREFIX | DT_END_ELLIPSIS);
        return CDRF_SKIPDEFAULT;
    }
    default:
        return CDRF_DODEFAULT;
    }
}

}  // namespace ds

// The table: a virtual ListView (LVS_OWNERDATA) with Name, Size, % of Folder and
// Modified, sortable by clicking a heading. Folders with tens of thousands of entries
// (C:\Windows\WinSxS) open instantly because rows are only formatted when drawn.
#pragma once

#include <windows.h>
#include <commctrl.h>

#include <functional>
#include <set>
#include <string>
#include <vector>

#include "core/format.h"
#include "core/listing.h"
#include "core/settings.h"

namespace ds {

class FileList {
public:
    // Asked for each row's size text (it depends on the running calculation).
    using SizeLabel = std::function<std::wstring(const Entry&)>;
    // Sent to the parent as WM_COMMAND's notification code when a heading click re-sorts.
    static constexpr WORD kSortChanged = 0x8001;

    bool create(HWND parent, int id, UINT dpi);
    HWND handle() const { return list_; }

    void setDpi(UINT dpi, UINT oldDpi);
    void applyTheme();
    void setSizeLabel(SizeLabel label) { sizeLabel_ = std::move(label); }

    // Replaces the rows (a new folder). Selection and scroll position start fresh.
    void setEntries(std::vector<Entry> entries);
    // Updates folder sizes in place, re-sorts, and keeps the selection.
    void updateEntries(const std::vector<Entry>& entries);
    const std::vector<Entry>& entries() const { return entries_; }

    void setSort(SortColumn column, bool ascending);
    SortColumn sortColumn() const { return sortColumn_; }
    bool sortAscending() const { return sortAscending_; }

    std::vector<const Entry*> selection() const;
    const Entry* focused() const;
    void selectPath(const std::wstring& path);
    void redraw();

    // WM_NOTIFY from the list or its header. Returns true when handled, with `result` set.
    bool handleNotify(NMHDR* header, LRESULT& result);

private:
    void sortEntries();
    void updateHeaderArrows();
    void reselect(const std::set<std::wstring>& paths, const std::wstring& focusedPath);
    int64_t folderTotal() const;
    LRESULT customDraw(NMLVCUSTOMDRAW* draw);

    HWND list_ = nullptr;
    UINT dpi_ = 96;
    std::vector<Entry> entries_;
    SortColumn sortColumn_ = SortColumn::Size;
    bool sortAscending_ = false;
    SizeLabel sizeLabel_;
    std::wstring textBuffer_;  // keeps LVN_GETDISPINFO text alive until the next request
    int64_t total_ = 0;
};

}  // namespace ds

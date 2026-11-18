// The Disk Scout window: menu bar, toolbar with the path bar, sidebar, table and status
// line, plus the model behind them (navigation history, folder listing on a background
// thread, and one calculation at a time), as in the Mac app's AppModel.
#pragma once

#include <windows.h>

#include <memory>
#include <string>
#include <vector>

#include "core/cache.h"
#include "core/listing.h"
#include "core/scan.h"
#include "core/settings.h"
#include "core/win7.h"
#include "core/winfs.h"
#include "ui/file_list.h"
#include "ui/path_bar.h"
#include "ui/sidebar.h"

namespace ds {

// Sent by a second copy of Disk Scout (WM_COPYDATA with this dwData): open this folder.
constexpr ULONG_PTR kOpenFolderCopyData = 0x44534F46;  // "DSOF"

class MainWindow {
public:
    static constexpr const wchar_t* kClassName = L"DiskScoutMainWindow";

    // Registers the window class and creates the (hidden) window. Returns nullptr on failure.
    static MainWindow* create(HINSTANCE instance, const std::wstring& startFolder);

    HWND handle() const { return window_; }
    void show(int showCommand);

private:
    struct ListingResult;

    explicit MainWindow(HINSTANCE instance) : instance_(instance) {}

    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static unsigned __stdcall listingThread(void* argument);
    LRESULT handleMessage(UINT message, WPARAM wParam, LPARAM lParam);

    // Setup and layout
    void onCreate();
    void createControls();
    void createFonts();
    void destroyFonts();
    void applyFonts();
    void applyTheme();
    void updateToolbarImages();
    void layout();
    void onDpiChanged(UINT dpi, const RECT* suggested);
    void paint(HDC dc);
    void restorePlacement();
    void rememberPlacement();

    // Navigation
    void open(const std::wstring& target, bool record = true, const std::wstring& select = L"");
    void openTyped(const std::wstring& text);
    void openEntry(const Entry& entry);
    void goBack();
    void goForward();
    void goUp();
    void reload();
    void onListed(ListingResult* result);
    void refreshDrives();

    // Calculating
    bool jobIsActive() const;
    bool jobCoversHere() const;
    bool hasMissingSizes() const;
    void scanButtonAction();
    void startScan(bool force, const std::wstring& target = L"");
    void cancelScan();
    void maybeAutoScan();
    void startPolling();
    void stopPolling();
    void refreshJob();
    void poll();
    void applyRememberedSizes();

    // Commands
    void onCommand(int id, int code, HWND control);
    void updateMenu(HMENU menu);
    void updateControls();
    void showContextMenu(POINT screen, bool fromKeyboard);
    std::vector<std::wstring> selectedPaths() const;
    void showSelectionInExplorer();
    void copySelectedPaths();
    void setAutoCalculate(bool on);
    void setDepth(int depth);
    void forgetSizes();
    void shutdown();

    std::wstring rootLabel(const std::wstring& path) const;
    std::wstring statusText() const;
    std::wstring countText() const;
    std::wstring messageText() const;

    // Dark menu bar (Windows 10 1809 and later, only while dark mode is on)
    bool drawDarkMenuBar(UINT message, WPARAM wParam, LPARAM lParam, LRESULT& result);
    void drawMenuBarUnderline();

    HINSTANCE instance_;
    HWND window_ = nullptr;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;
    HFONT font_ = nullptr;
    HFONT boldFont_ = nullptr;
    HFONT messageFont_ = nullptr;

    HWND navToolbar_ = nullptr;
    HIMAGELIST navImages_ = nullptr;
    HIMAGELIST navDisabledImages_ = nullptr;
    HWND calculateButton_ = nullptr;
    HWND autoCheck_ = nullptr;
    HWND autoLabel_ = nullptr;
    HWND depthLabel_ = nullptr;
    HWND depthCombo_ = nullptr;
    HWND infoBar_ = nullptr;
    PathBar pathBar_;
    Sidebar sidebar_;
    FileList fileList_;

    RECT toolbarRect_{};
    RECT statusRect_{};
    RECT listArea_{};
    RECT splitterRect_{};
    bool draggingSplitter_ = false;

    // Model
    std::shared_ptr<SizeCache> cache_;
    Settings settings_;
    std::wstring startFolder_;
    std::wstring home_;
    std::wstring path_;
    std::vector<std::wstring> back_;
    std::vector<std::wstring> forward_;
    std::vector<Drive> drives_;
    bool loading_ = false;
    std::wstring loadError_;
    bool hasTotal_ = false;
    Remembered total_;
    uint64_t volumeTotal_ = 0;
    uint64_t volumeFree_ = 0;
    int listingToken_ = 0;
    std::wstring selectAfterListing_;
    std::shared_ptr<ScanJob> job_;
    ScanSnapshot snapshot_;
    bool hasSnapshot_ = false;
    bool polling_ = false;
    std::wstring autoTriedFor_;
    bool shutDown_ = false;
};

}  // namespace ds

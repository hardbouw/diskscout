# Disk Scout for Windows — plan

A native Windows sibling of the Mac and Linux apps: the same read-only browser with folder sizes, remembered totals, depth, auto-calculate and one background calculation at a time. It replaced an earlier WebView2 wrapper (in Git history), which needed .NET 10, the WebView2 runtime and Python. Like the other versions it never deletes, moves or uploads anything.

The goal is a single `.exe` that runs on any PC from Windows 7 SP1 to Windows 11 with nothing else installed: no .NET, no Visual C++ redistributable, no WebView2, no Python, no Java, no installer.

## Decisions

| Topic | Choice |
| --- | --- |
| Target | Windows 7 SP1, 8, 8.1, 10 and 11, 32-bit and 64-bit. Windows 11 on ARM runs the x64 build under emulation. |
| Language and UI | C++17 against the plain Win32 API: `user32`, `gdi32`, `comctl32` v6 (ListView, TreeView, toolbar, status bar, progress bar), `shell32`, `shlwapi`, `ole32` and `uxtheme`. All of these ship with every Windows version since Vista. No MFC, ATL, WTL, Qt, .NET, WinRT, XAML, Direct2D or WebView2. |
| Toolset | **MSVC v143 (14.44, Visual Studio 2022 Build Tools)**, which is installed here. VS 2026's v145 toolset (14.50 and 14.52, also installed) can no longer target Windows 7, 8 or 8.1 ([MSVC 14.50 notes](https://learn.microsoft.com/en-us/cpp/overview/what-s-new-for-msvc), [supported platforms](https://learn.microsoft.com/en-us/cpp/overview/supported-platforms-visual-cpp)), so the build script pins 14.44 and stops with an error if it can't find it. If v143 ever becomes hard to get, the fallback is MinGW-w64 (an msvcrt build such as WinLibs), which also builds Windows 7 binaries from the same sources. |
| Runtime | The C/C++ runtime is linked statically (`/MT`). The `.exe` imports only system DLLs: no `VCRUNTIME140.dll`, no `ucrtbase.dll` (Windows 7 doesn't have it without update KB2999226), and no `api-ms-win-crt-*`. A check after every build enforces this (see "Staying Windows 7 compatible"). |
| Builds | Two from the same sources: **`DiskScout.exe` (x64)** for 64-bit Windows, which is almost every PC, and **`DiskScout-x86.exe`** for 32-bit Windows 7, 8 and 10. Each is one portable file of a few hundred kB that runs from any folder or a USB stick. |
| Folder | The native app takes over `windows/`. The C# wrapper (`*.cs`, `DiskScout.csproj`) is removed once the native app works, and stays in Git history. `winfs.py` and the Windows support in `app.py` stay, so `py app.py` keeps working on Windows. |
| Elevated access | None. The manifest asks for `asInvoker`. Folders that need administrator rights are counted as unreadable, as in the web version on Windows. |
| Size units | `StrFormatByteSizeW`: 1024-based units labelled KB/MB/GB, the same as Explorer and the web version (`formatBytes` in `web/app.js`). The Mac and Linux apps use decimal units because Finder and GNOME Files do. Each app matches its platform's file manager. |
| Look | Standard controls with visual styles (comctl32 v6 from the manifest) and the `Explorer` theme on the list and sidebar, so the app looks native on each Windows version. GDI only. Dark mode is the optional milestone W8. |

## What carries over

The Windows rules already exist in Python (`winfs.py` and the Windows parts of `app.py`), and the Mac and Linux sources give the app structure. Each part gets a C++ counterpart in `windows/src/`:

| From | Windows (`windows/src/`) | Notes |
| --- | --- | --- |
| `winfs.py` | `winfs.cpp` | Reading a folder with `GetFileInformationByHandleEx(FileIdBothDirectoryInfo)` (Vista and later), name-surrogate test for links, `\\?\` long paths, drive list and names ("Local Disk (C:)"), `has_unique_file_ids` (NTFS/ReFS), `SetErrorMode` so empty card readers don't show a dialog. Fallback for filesystems that refuse to list with IDs: `FindFirstFileExW(FindExInfoBasic, FIND_FIRST_EX_LARGE_FETCH)`, which Windows 7 supports. |
| `app.py`: `split_path`, `parent_of`, `relative_depth`, `crumbs` | `paths.cpp` | Must give **exactly** the same strings as Python's `ntpath`, because they're the cache keys: `C:\` → (`""`, `C:\`), `C:\Users` → (`C:\`, `Users`), `C:\Users\Hardus\Documents` → (`C:\Users\Hardus`, `Documents`). Home is `%USERPROFILE%`, which is what Python's `Path.home()` uses, so the keys match between the two apps. |
| `Scanner.swift` `SizeCache`, `linux/src/cache.rs` | `cache.cpp`, `json.cpp` | Same file as the web version on Windows: `%LOCALAPPDATA%\DiskScout\sizes.json`, `{"version":1,"entries":{parent:{name:[bytes,at]}}}`, 30-day expiry, `adjustAncestors`. A small JSON reader and writer handles only this shape. The writer escapes every non-ASCII UTF-16 unit as `\uXXXX`, as Python's `json.dump` does, so `app.py` reads it whatever the code page, and names with unpaired surrogates (possible on NTFS) round-trip. Saved atomically: write `sizes.json.tmp`, then `MoveFileExW(MOVEFILE_REPLACE_EXISTING)`. |
| `Scanner.swift` `ScanJob`, `app.py` `run_scan` / `read_directory_windows`, `linux/src/scan.rs` | `scan.cpp` | Same depth-first walk with an explicit stack, depth limit for what's remembered, 15-minute reuse for automatic scans, cancel flag, and a snapshot behind an `SRWLOCK`. One worker thread (`CreateThread`). Folders count no bytes of their own. On NTFS/ReFS every file ID goes into a "seen" set, since the listing has no link count, held in an open-addressing hash set of 64-bit IDs (about 25 MB for the 1.4 million items on `C:\`). |
| `linux/src/status.rs`, `format.rs` | `format.cpp` | Status and size wording word for word ("calculated 5 min ago", items checked, "… items Windows couldn't read"), with Explorer-style sizes and the user's locale for dates (`GetDateFormatEx` / `GetTimeFormatEx`, Vista and later). |
| `AppModel.swift`, `linux/src/window.rs` (model parts) | `model.cpp` | Navigation history, folder listing on a background thread, auto-calculate, polling the scan every 0.4 s with `SetTimer`, size labels ("Scanning…", "Waiting…", "Not calculated"). |
| `linux/src/settings.rs`, the wrapper's `window.json` | `settings.cpp` | `%LOCALAPPDATA%\DiskScout\settings.json`: auto-calculate, depth, last folder, sort column, sidebar width and window placement (`GetWindowPlacement`). |
| `windows/Program.cs` | `main.cpp` | One window at a time: a named mutex, and opening Disk Scout again brings the open window to the front. |
| `Views.swift`, `linux/src/window.rs` (UI) | `ui/*.cpp` | See "Window" below. |

The scanner, cache, JSON, paths and formatting have no UI dependency, so they're tested on their own by a console test program (see W1).

## Windows differences

### Reading folders and counting

These are the rules the web version uses on Windows now (see `windows/README.md`, "Windows sizes and boundaries"), unchanged:

- **Sizes** are allocated bytes (`AllocationSize`, Explorer's **Size on disk**). OneDrive files that are only in the cloud take 0. Compressed and sparse files count what they actually use.
- **Hard links** are counted once by file ID on NTFS and ReFS. Other filesystems (FAT, exFAT, most network shares) don't have stable IDs or hard links, so everything there is counted.
- **Links aren't followed.** Symbolic links, junctions and volume mount points (reparse points whose tag is a name surrogate) show with ↗ and count as 0. OneDrive's cloud-file reparse points aren't name surrogates, so those folders are walked normally. As a result, a scan stays on one drive without comparing devices.
- **Long paths**: every file-system call uses the `\\?\` (or `\\?\UNC\`) prefix. Paths are shown without it.
- **Nothing touches file contents.** Icons come from `SHGetFileInfoW(SHGFI_USEFILEATTRIBUTES | SHGFI_SYSICONINDEX)` by extension, so listing a OneDrive folder never downloads files.

### The 32-bit build on 64-bit Windows

A 32-bit program on 64-bit Windows sees `C:\Windows\SysWOW64` when it opens `C:\Windows\System32`, which would give wrong sizes. The x86 build checks `IsWow64Process`. If the check is true, it calls `Wow64DisableWow64FsRedirection` on the scan and listing threads only, never on the UI thread, where shell calls need redirection. It's also linked `/LARGEADDRESSAWARE`. The x64 build has no such code path.

### Locations

As in the wrapper: **Home** (`%USERPROFILE%`) plus each ready drive, named as Explorer names them, with the drive's own Explorer icon. There's no **Computer**: Windows has no single root, and a total across all drives isn't a folder size. Drives appear and disappear with `WM_DEVICECHANGE` (`DBT_DEVICEARRIVAL` / `DBT_DEVICEREMOVECOMPLETE`). The label of a network drive isn't read, because that can hang on a disconnected share, and listing happens on a background thread with a Stop button, so a slow share never freezes the window.

### Desktop integration

| Mac | Windows |
| --- | --- |
| `NSWorkspace.open` (double-click a file) | `ShellExecuteExW` with the default verb. Files without an association get Windows' own Open With dialog. |
| Show in Finder | **Show in Explorer**: `SHOpenFolderAndSelectItems` (XP and later), which also selects several items in one window |
| Copy Path | `CF_UNICODETEXT` on the clipboard. Several items are copied one path per line. |
| Finder icons | The system image list (`SHGetFileInfoW`), by type |
| Volume bar | `GetDiskFreeSpaceExW`: "45.2 GB free of 237 GB", turning red above 90% used (`PBM_SETSTATE`), as Explorer does |
| Full Disk Access link | A plain note: "Some folders need administrator rights and can't be read. They're counted as unreadable." No elevation, no UAC prompt. |

## Window

One top-level window, default 1080 × 700, minimum 640 × 420, laid out like the other versions:

- **Menu bar**, the Windows equivalent of the Mac menus:
  - **File**: Open, Show in Explorer, Copy Path, Exit.
  - **Go**: Back, Forward, Enclosing Folder, Home, one item per drive, Choose Folder… (`IFileOpenDialog` with `FOS_PICKFOLDERS`, Vista and later).
  - **Sizes**: Calculate Sizes / Stop, Recalculate Everything Here, Calculate Size of "…", Auto-calculate ✓, Depth ▸ 1–6, Forget Remembered Sizes.
  - **Help**: Keyboard Shortcuts, About Disk Scout.
- **Toolbar**: Back, Forward, Enclosing Folder and Refresh, then the **path bar** (one flat button per folder, starting with the drive's name, with `Ctrl+L` or a click on the empty part switching it to an editable box where a path can be typed), then **Calculate Sizes / Stop / Recalculate**, **Auto-calculate** and **Depth** on the right. Toolbar glyphs come from the best icon font Windows has: Segoe Fluent Icons on 11, Segoe MDL2 Assets on 10, Segoe UI Symbol on 7 and 8. That gives crisp icons at any DPI with no image files.
- **Sidebar** (TreeView, `Explorer` theme): Locations (Home), Drives, and the free-space bar for the current folder's drive at the bottom. A splitter sets its width, which is remembered.
- **Table**: a virtual ListView (`LVS_OWNERDATA`), so folders with tens of thousands of entries (`C:\Windows\WinSxS`) open instantly. Columns: Name (icon and name, ↗ for links), Size, % of Folder (a custom-drawn bar plus percentage), and Modified. Click a heading to sort, with the arrow in the header. Size descending is the default. Several items can be selected. Double-click or Enter opens.
- **Right-click menu** (also Shift+F10 and the Menu key): Open, Calculate Size of "…", Show in Explorer, Copy Path(s).
- **Status bar**: the same status text as the other versions, plus the item count.
- **Empty and error states**, drawn in the list area: empty folder, folder that couldn't be opened (with Windows' message, such as "Access is denied.").
- **Live sizes during a scan**: rows show "Scanning…" and "Waiting…" and re-sort as sizes arrive.

Keyboard shortcuts follow Explorer where one exists, and otherwise the Linux app with Ctrl for ⌘:

| Action | Shortcut |
| --- | --- |
| Back / Forward | `Alt+←` / `Alt+→`, `Backspace` for Back, mouse buttons 4 and 5 |
| Enclosing folder | `Alt+↑` |
| Home | `Alt+Home` |
| Type a path | `Ctrl+L`, `Alt+D` or `F4` |
| Refresh | `F5`, `Ctrl+R` |
| Calculate / Stop | `Ctrl+K` |
| Recalculate everything here | `Ctrl+Shift+K` |
| Copy Path | `Ctrl+Shift+C` (`Ctrl+C` too while the table has focus) |
| Show in Explorer | `Ctrl+E` |
| Keyboard shortcuts | `F1` |
| Quit | `Alt+F4` |

### DPI and fonts

The manifest declares `PerMonitorV2` with per-monitor and system-aware fallbacks. Windows 10 and 11 rescale per monitor (`WM_DPICHANGED`, with `GetDpiForWindow` loaded at runtime). Windows 7 uses the system DPI. All sizes are computed from the DPI, never fixed pixels. Text uses the system message font (`SystemParametersInfoW(SPI_GETNONCLIENTMETRICS)`): Segoe UI on all target versions. High-contrast themes work because only system colours are used.

## Staying Windows 7 compatible

The build guards against newer APIs, so this is checked on every build rather than found out on an old PC:

1. **Headers**: `_WIN32_WINNT=0x0601`, `WINVER=0x0601` and `NTDDI_VERSION=0x06010000` hide every API newer than Windows 7 from the Windows SDK 10.0.26100 headers (installed here), so using one by accident is a compile error.
2. **Linker**: `/SUBSYSTEM:WINDOWS,6.01`, so the `.exe` header says Windows 7 and the loader accepts it there.
3. **Newer features are optional.** Functions newer than Windows 7 are loaded at runtime with `GetProcAddress`, and the app falls back silently when they're missing: `GetDpiForWindow`, `AdjustWindowRectExForDpi` and `SystemParametersInfoForDpi` (Windows 10 1607), and anything in W8. The dark title bar uses attribute 20 of `DwmSetWindowAttribute`, which Windows 7 has but refuses that attribute, so the call just fails there.
4. **Import check**: `windows/tools/check-imports.ps1` runs `dumpbin /imports` on both `.exe` files after each build. It fails if a DLL outside `windows/tools/allowed-imports.txt` appears (`kernel32`, `user32`, `gdi32`, `comctl32`, `shell32`, `shlwapi`, `ole32`, `oleaut32`, `uxtheme`, `dwmapi`, `advapi32`), or if a function appears that isn't on the list. The list holds only Windows 7 exports, so adding an import means checking it against Windows 7 first.
5. **Manifest**: `supportedOS` entries for Windows 7, 8, 8.1 and 10/11, common controls v6, the DPI settings above, `longPathAware` (ignored where it isn't supported, and the `\\?\` prefix covers older versions anyway) and `asInvoker`.
6. **Real machines**: W6 runs the app on Windows 7 SP1 (32-bit and 64-bit) and Windows 10 32-bit in VMs, and on Windows 11 here.

## Layout

```
windows/
  build.ps1                 builds x64 and x86, runs the tests and the import check, installs
  uninstall.ps1
  README.md
  app.ico                   the existing icon
  res/  DiskScout.rc, DiskScout.manifest, resource.h   (menus, accelerators, strings, version info)
  src/  main.cpp
  src/core/  paths, winfs, json, fileio, cache, scan, listing, settings, format, win7
  src/ui/  main_window (with the model), sidebar, path_bar, file_list, shell, theme, dpi, dialogs
  tests/  tests.cpp (unit tests), scan_check.cpp (command-line scan, like linux/src/bin/scan-check.rs)
  tools/  check-imports.ps1, allowed-imports.txt, compare_with_web.py
```

`build.ps1` finds VS 2022's v143 tools with `vswhere`, calls `vcvarsall.bat <arch> -vcvars_ver=14.44` and runs `cl`, `rc` and `link` directly: `/std:c++17 /utf-8 /W4 /permissive- /O2 /GL /MT /EHsc`, plus `/LTCG /OPT:REF /OPT:ICF`. There's no `.vcxproj`, because opening one in VS 2026 offers to retarget it to v145, which would quietly drop Windows 7. Output goes to `windows/build/x64/` and `windows/build/x86/`, which are ignored by Git.

## Milestones

**W0 – Toolchain and skeleton.** Commit the pending WebView2 work first, so it's in history and PL-005's commit subject exists. Then: the layout above, `build.ps1` with the pinned toolset, both architectures, the manifest, icon and version resource, the import check, and `.gitignore` entries for `windows/build/`. Done when an empty window with the menu bar opens from both builds on this PC, `dumpbin /dependents` lists only system DLLs, and the import check passes.
*Done (2026-11-17).* Both builds open a 1080 × 700 window with the menu bar and close with exit code 0. They're 143 kB (x64) and 116 kB (x86) and import only from `kernel32`, `user32`, `gdi32`, `comctl32` and `ole32`, with no C runtime DLL. The 125 imports were checked by hand: the newest are Vista-era (SRW locks, condition variables, `Fls*`). *Changed while building:* the WebView2 wrapper moved to `windows/webview2/`, so it still builds until W7 retires it. DLLs load from System32 only, because a portable `.exe` often runs from Downloads, where a planted DLL could be waiting. `uxtheme` and `dwmapi` aren't Windows "known DLLs", so when W2 starts using them they must be delay-loaded or loaded with `loadSystemLibrary`.

**W1 – Core port.** `paths`, `winfs`, `json`, `cache`, `scan`, `settings` and `format`. `tests.exe` covers, on temporary folder trees: hard links (`CreateHardLinkW`) counted once, junctions (`mklink /J`, no administrator needed) shown as links and not followed, symbolic links when Developer Mode allows them (skipped otherwise), paths longer than 260 characters, a compressed file (`compact /c`) and a sparse file at their allocated size, depth limiting what's remembered, 15-minute reuse, cancel, `adjustAncestors`, 30-day expiry, and path splitting against a table generated from Python's `ntpath`. For the cache, a file written by `app.py` must load, and a file written by the native app must load in `app.py`. Done when `tests.exe` passes on both builds and `scan_check.exe` matches the web version's scanner (`tools/compare_with_web.py`, which runs `app.py`'s `run_scan` on the same folder) on `%USERPROFILE%`, `C:\Program Files` and `C:\Windows` to within 0.1%. Files that change between the two runs account for any difference. Record the time for all of `C:\`: the web version takes about 100 s for 1.4 million items, and the native one should be several times faster.
*Done (2026-11-17).* `tests.exe` passes all 149 checks on both builds; the x86 run is a 32-bit program on 64-bit Windows, so it covers turning System32 redirection off. `compare_with_web.py --arch both` gives identical totals and item counts: Home 57.163 GB (6.9 s native, 27.8 s web), `C:\Program Files` 20.786 GB (1.0 s against 7.5 s) and `C:\Windows` 42.396 GB (28–38 s against 68 s), on both builds. Each app also reads the other's cache file the same way. The full `C:\` timing hasn't been taken yet. *Changed while building:* a new scan waits for the cancelled one to finish (`ScanJob::start` with `previous`), and saves are serialised, so only one walk and one save run at a time, as with `app.py`'s single worker. The unreadable count reads "… items Windows couldn't read.", as the Mac app's does.

**W2 – Main window.** Menu bar, toolbar with icon-font glyphs, path bar, sidebar with drives and the free-space bar, splitter, the virtual table with sorting, listing on a background thread, navigation history, opening files, Show in Explorer, Copy Path, icons, drives appearing and disappearing, single instance, and remembering the last folder and window placement.
*Working, partly checked (2026-11-18).* Captures of the x64 build on Home, `C:\Windows` and `C:\Program Files` show the sidebar, path bar, toolbar, table with icons, % bars and dates, status line and item count working. Written but not yet checked by hand: typing a path, the context menu, the Go menu's drives, Copy Path, Show in Explorer, Choose Folder, the single-instance hand-over (`DiskScout.exe <folder>` opens the folder in the running window), the splitter, and drives appearing. *Changed while building:* the toolbar glyphs are drawn into an image list rather than used as button text, so screen readers and tooltips get real names ("Back (Alt+Left)"); there's no splitter control, the window handles the drag; double-clicking a link or junction opens its target folder, which is then scanned on its own; typing a file's path opens its folder with the file selected.

**W3 – Calculating.** Calculate / Stop, Recalculate, Calculate Size of one folder, auto-calculate, depth, live sizes during a scan, status text, the unreadable-items note, Forget Remembered Sizes, and saving the cache on every way out: closing the window, Alt+F4, and log-off or shutdown (`WM_QUERYENDSESSION` / `WM_ENDSESSION`, which give the app a few seconds and then end it).
*Working (2026-11-18).* Auto-calculate starts on its own; rows show "Waiting…" and "Scanning…" and re-sort as sizes arrive; the button switches between Calculate Sizes, Stop and Recalculate; closing the window saved `settings.json` and `sizes.json`. Not yet checked by hand: Forget Remembered Sizes, Calculate Size of one folder, and saving at log-off.

**W4 – Polish.** Keyboard shortcuts and the F1 shortcuts window, About dialog, empty and error states, keyboard-only use, screen-reader names (standard controls already provide MSAA/UI Automation, and the % bar column has its text too), high contrast, and DPI at 100/125/150/200% including moving between monitors. Check performance on `C:\`: the window stays responsive while a scan runs, and `WinSxS` opens without a pause.
*Mostly done (2026-12-23).* About opens the shared AboutKit page (`tools/make-about.ps1`). Not yet checked: screen readers, high contrast, moving between monitors with different scaling.

**W5 – Install and release.** `build.ps1` installs the build that matches this PC to `%LOCALAPPDATA%\Programs\Disk Scout` with a Start menu shortcut, closing a running copy first, as the wrapper's script does. `uninstall.ps1` removes it (`-RemoveData` also deletes `%LOCALAPPDATA%\DiskScout`). `build.ps1 -Release` writes `windows/dist/DiskScout.exe`, `DiskScout-x86.exe` and a zip of both with a short read-me. On other PCs, there's nothing to install: copy the `.exe` and run it.
*Released as 0.1.0 (2026-12-23)* as two portable `.exe` files, without an installer or `uninstall.ps1`.

**W6 – Compatibility pass.** Run through a checklist on Windows 7 SP1 x64 and x86, Windows 10 32-bit and Windows 11 (this PC), and on Windows 8.1 if an image is at hand. Windows 11 Home has no Hyper-V, so the VMs run in VirtualBox, from installation media you supply. The checklist: it starts with no prompts or missing-DLL errors, visual styles and fonts are right, Home and `C:\` scan, hard links in `C:\Windows` count once, Show in Explorer selects the item, a USB stick appears and disappears, 125% and 150% DPI, and long paths. The x86 build also runs on 64-bit Windows 11 and must give the same `C:\Windows` total as the x64 build.

**W7 – Documentation and the log.** Update the top-level `README.md` ("Windows app" under "Run it", and the Windows section of "How sizes are counted"), rewrite `windows/README.md` for the native app, and remove the C# wrapper. In `PLATFORM_LOG.md`, the **Windows** column becomes the native app, and the **Web** column covers `app.py` on the Mac and on Windows. Add the entry for the native app, and recheck every open entry's Windows column against the new code.
*Done (2026-12-23).* The C# wrapper is removed.

**W8 – Dark mode (optional).** On Windows 10 1809 and later, follow the system's app mode: dark title bar, the `DarkMode_Explorer` theme on the table and sidebar, dark menus and dialogs, and custom colours for the toolbar, path bar and status bar. Parts of this rely on undocumented `uxtheme` exports, so everything loads at runtime and the app falls back to light silently. Windows 7 and 8 stay light. It's kept separate because it's the only part that relies on undocumented APIs.
*Mostly built (2026-11-18), ahead of W4–W7 because the colours had to be designed in from the start.* Title bar, menu bar (drawn through the undocumented `WM_UAHDRAWMENU` messages), context menus, toolbar, path bar, sidebar, table, scroll bars, free-space bar and status line follow dark mode. `DISKSCOUT_THEME=dark` or `light` overrides the system setting for testing. Open: the column headings were still light in the last capture; the build now gives the header the `DarkMode_ItemsView` theme, which hasn't been checked yet.

## Out of scope for v1

- Deleting, moving or cleaning anything (all versions are read-only).
- Running as administrator, a service, or reading the NTFS master file table directly (WizTree-style speed needs administrator rights).
- A native ARM64 build. The x64 build runs on Windows 11 ARM under emulation. Adding one later needs only the ARM64 v143 tools and a third target in `build.ps1`.
- Code signing and an installer (MSI/MSIX). Without a signature, Windows 10 and 11 SmartScreen warns the first time a downloaded copy runs ("More info" → "Run anyway"). A certificate is the only fix and can be added later without code changes.
- Windows XP and Vista. Supporting them would mean giving up `FileIdBothDirectoryInfo`-era APIs on XP and the v143 runtime on both.
- Per-file icons for `.exe`, `.ico` and `.lnk` files, which are read from each file. Icons are by type in v1.
- A total for all drives together ("Computer").

## Host setup

Already installed on this PC: Visual Studio 2022 Build Tools with MSVC 14.44 (x64 and x86), the Windows SDK 10.0.26100, and Python 3.14 for the comparison script. Nothing else is needed to build. For W6: VirtualBox and Windows 7 SP1 and Windows 10 32-bit installation media.

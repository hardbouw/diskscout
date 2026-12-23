# Disk Scout for Windows (native)

The native Windows app: C++ and the plain Win32 API, with the C/C++ runtime linked in, so a single `DiskScout.exe` runs on Windows 7 SP1 to 11 with nothing else installed (no .NET, no Visual C++ redistributable, no WebView2, no Python). The design and milestones are in [WINDOWS_PLAN.md](../WINDOWS_PLAN.md).

**Status:** 0.1.0 is the first release. Checked on Windows 11 (the x64 and x86 builds); not yet run on Windows 7, 8 or 10 (W6 in the plan).

To try it: build, then run `windows\build\x64\DiskScout.exe` (or `x86`), optionally with a folder as the argument. It keeps its settings and remembered sizes in `%LOCALAPPDATA%\DiskScout`, shared with `py app.py`.

## Build

Needs the **Visual Studio 2022 C++ build tools (v143, MSVC 14.3x/14.4x)**: in the Visual Studio Installer, "Desktop development with C++" in VS 2022 Build Tools, or the "MSVC v143 - VS 2022 C++ x64/x86 build tools" component in VS 2026. The VS 2026 tools themselves (v145) can't build for Windows 7, so the script won't use them.

```powershell
powershell -ExecutionPolicy Bypass -File windows\build.ps1
```

This builds `windows\build\x64\DiskScout.exe` and `windows\build\x86\DiskScout.exe` (`-Arch x64` or `-Arch x86` for one, `-DebugBuild` for a debug build with a `.pdb`). No administrator rights are needed. Run it as a normal user: over SSH or as administrator, Windows lets the tests read the folder that should be locked, and 8 checks fail.

## Staying Windows 7 compatible

- The build defines `_WIN32_WINNT=0x0601`, so the Windows SDK headers hide every API newer than Windows 7, and links with `/SUBSYSTEM:WINDOWS,6.01`.
- Newer functions are looked up at runtime with `optionalFunction()` in [`src/win7.h`](src/win7.h), with a fallback when they're missing (for example `GetDpiForWindow`).
- After linking, [`tools/check-imports.ps1`](tools/check-imports.ps1) fails the build if the `.exe` imports anything not in [`tools/allowed-imports.txt`](tools/allowed-imports.txt), which lists only functions checked to exist on Windows 7 SP1. A C runtime DLL (`VCRUNTIME140.dll`, `ucrtbase.dll`) would fail it too. When the check fails after a code change, look up each new function's "Minimum supported client" on Microsoft Learn: add it to the list if it says Windows 7 or earlier, otherwise load it at runtime.
- DLLs are loaded from System32 only (`hardenDllSearch`, `loadSystemLibrary`), because a portable `.exe` often runs from the Downloads folder.

## Layout

| Path | |
| --- | --- |
| `build.ps1` | Finds the v143 tools with `vswhere`, then runs `cl`, `rc` and `link` for each architecture and checks the imports. There's no `.vcxproj`: VS 2026 would offer to retarget it to v145. |
| `res/` | Manifest (common controls 6, DPI awareness, `asInvoker`, supported Windows versions), menus, keyboard shortcuts and version information. The icon is `app.ico`. |
| `src/main.cpp` | Startup, one window at a time, and the message loop. |
| `src/core/` | Everything without a window: reading folders with file IDs (`winfs`), path rules that match `app.py`'s cache keys (`paths`), the cache and its JSON (`cache`, `json`), the scanner (`scan`), listing (`listing`), settings, wording (`format`), and runtime lookup of newer functions with safe DLL loading (`win7`). |
| `src/ui/` | The window and its model (`main_window`), table (`file_list`), sidebar, path bar, shell calls (`shell`), colours and dark mode (`theme`), DPI helpers and dialogs. |
| `tests/` | `tests.cpp` (run by `build.ps1`) and `scan_check.cpp`, a command-line scan: `scan_check.exe <folder> [--depth N] [--json]`. |
| `tools/` | `make-about.ps1` (packs the shared About page into one HTML file inside the `.exe`; Help > About Disk Scout opens it in the browser), the import check and its allowlist, and `compare_with_web.py`, which checks the native scanner's totals against `app.py`'s on real folders. |

# Disk Scout

Disk Scout is a small, read-only app for finding large files and folders. On the Mac it comes as a native SwiftUI app and as the original web version (a local Python server with a browser interface). There's also a native Linux app in [`linux/`](linux/), a Windows app in [`windows/webview2/`](windows/webview2/) (for now a window around the web version; a native Windows app is being built in [`windows/`](windows/), see [WINDOWS_PLAN.md](WINDOWS_PLAN.md)) and an Android version in [`android/`](android/). Nothing is uploaded, and no version can delete or modify files.

## Run it

### Native Mac app (recommended)

```sh
macos/build.sh
```

This compiles the native SwiftUI app in [`macos/`](macos/) (it needs Xcode or the Command Line Tools) and installs **Disk Scout.app** in `~/Applications`, so you can open it from Spotlight, Launchpad or Finder. It doesn't need Python or a browser. Pass a folder to install it somewhere else, for example `macos/build.sh /Applications`. Run the script again after changing the Swift sources.

The app is signed ad hoc, not with a developer certificate. macOS may ask for access to folders such as Documents the first time it measures them. To measure protected folders such as Mail or Safari data, add Disk Scout under System Settings › Privacy & Security › Full Disk Access (use the **Allow Full Disk Access…** link in the app). After a rebuild, macOS may ask again.

Extras in the native app: a sidebar with mounted volumes, Finder icons, a Modified column, right-click **Show in Finder**, **Copy Path** and **Calculate Size**, double-click to open files, and Go/Sizes menus with shortcuts (`⌘[` `⌘]` back/forward, `⌘↑` enclosing folder, `⌘K` calculate, `⇧⌘K` recalculate everything). Sizes use decimal units, as Finder does.

### Native Linux app

```sh
linux/install.sh
```

This builds the GTK 4 / libadwaita app in [`linux/`](linux/) and installs it for your user under `~/.local`, so **Disk Scout** appears in the GNOME app grid. It needs Rust and the GTK 4 and libadwaita development packages; [`linux/README.md`](linux/README.md) has the one-line `dnf` and `apt` commands, the Flatpak build for other distros, and `linux/uninstall.sh`. No administrator access is needed, and the app never asks for it: folders that belong to other users or the system are counted as unreadable.

The Linux app has the same features as the Mac app, with **Show in Files** instead of Show in Finder, the Go and Sizes items in the main menu (**☰**), and Ctrl in place of ⌘ (`Alt+←` `Alt+→` back/forward, `Alt+↑` enclosing folder, `Ctrl+K` calculate, `Ctrl+Shift+K` recalculate everything, `Ctrl+?` for all shortcuts). Remembered sizes are kept in `~/.cache/diskscout/sizes.json`, in the same format as the Mac app's.

### Windows app

```powershell
powershell -ExecutionPolicy Bypass -File windows\webview2\build.ps1
```

This builds the app in [`windows/webview2/`](windows/webview2/) and installs **Disk Scout** for your user in `%LOCALAPPDATA%\Programs\Disk Scout`, with a Start menu shortcut. No administrator access is needed. It's a WebView2 window around the web version: it starts `app.py` in the background and stops it when the window closes, so it needs Python 3.9 or newer, plus the .NET 10 SDK to build. A native Windows app will replace it later ([WINDOWS_PLAN.md](WINDOWS_PLAN.md)). [`windows/webview2/README.md`](windows/webview2/README.md) has the details and `windows\webview2\uninstall.ps1`.

On Windows the locations are Home and each drive (**Local Disk (C:)** and so on), and the reveal button is **Show in Explorer**. Remembered sizes are kept in `%LOCALAPPDATA%\DiskScout\sizes.json`, in the same format as the other versions.

### Web version

The original browser version still works and shares the same remembered sizes:

```sh
python3 app.py
```

It opens at <http://127.0.0.1:8765>. Press `Ctrl+C` to stop it. Options: `--port 9000`, `--no-browser`, `--background` (quiet, and stops after 20 idle minutes), and `--exit-with PID` (stops when that process exits; the Windows app uses it). It runs on Windows too (`py app.py`), where it uses the Windows app's remembered sizes.

## Use it

- Start in **Home**, or jump to **Computer** or a volume (the sidebar in the Mac and Linux apps, **Go to…** on the web).
- Click a folder to open it. Back and forward work as in Finder. `⌘↑` goes up one folder.
- **Auto-calculate** works out folder sizes as soon as you open a folder that hasn't been calculated. Turn it off to calculate only when you select **Calculate folder sizes**.
- **Depth** sets how many levels of subfolders to remember from one calculation. With depth 3, calculating Home also gives you the sizes inside `Library`, `Library/Containers` and `Library/Containers/*` straight away.
- Sizes are remembered, including after a restart (`~/Library/Caches/DiskScout/sizes.json`, entries older than 30 days are dropped). Select **Recalculate** for fresh numbers. Automatic calculations reuse subfolder totals from the last 15 minutes to save time.
- Click a column heading to sort by size or name. Use **Show in Finder** to reveal an item.

## How sizes are counted

- Disk usage uses allocated blocks when macOS reports them, which can differ from a file's displayed/logical size.
- Symbolic links aren't followed, and hard-linked files are counted once.
- Scans stay on one volume, and skip `/System/Volumes/Data`, which macOS already shows through `/Users`, `/Applications` and the other firmlinked folders. Calculating **Computer** therefore doesn't count your data twice.
- macOS may deny access to some protected folders; those are counted in the scan's unreadable-item total.
- **On Windows**, sizes are the space allocated on disk, as Explorer's **Size on disk** shows it: files only in the cloud (OneDrive's "online-only" files) count as 0, and compressed files count at their compressed size. Hard links are recognised by file ID on NTFS and ReFS and counted once, which matters because Windows hard-links most of `System32` into `WinSxS` (on the development machine that's 66,000 links, and counting them again would add over 12 GB to `C:\Windows`). Symbolic links, junctions (such as `Application Data` in your home folder) and folders where another drive is mounted are shown with ↗ and not followed, so a scan stays on one drive. OneDrive folders are followed normally. Folders that need administrator rights are counted as unreadable; the app never asks to run as administrator.
- **On Linux**, scans stay on one filesystem but do cross into its other mounts, so **Computer** includes `/home` when it's a btrfs subvolume of the same disk (as on Fedora). Virtual filesystems such as `/proc`, `/sys` and `/tmp` show as **Not on disk**, other partitions and drives (such as `/boot`) as **Other drive**, and bind mounts as **Shown twice**; none of these are counted. Symbolic links aren't followed, but each link's own space is counted, as `du` does. Totals match `du`; on btrfs, compressed and reflinked files count at their uncompressed size, and snapshots inside a scanned folder are counted in full.

The web version's server binds only to `127.0.0.1`, rejects requests from other websites, and uses Python's standard library (on Windows, `winfs.py` calls the Windows API through `ctypes`); no packages or administrator access are required. If macOS asks for access to a protected location, grant it only if you want to inspect that location.

## Changes across versions

Every bug fix, feature and change is logged in [PLATFORM_LOG.md](PLATFORM_LOG.md), in the same commit as the code, so that it reaches every version it applies to. Before working on a version, read its open entries. When you change one version, mark the others `?`, then check each against that version's code: `todo`, ✓ with the commit subject, or `n/a` with the reason. Many changes are unique to one platform, so don't assume either way.

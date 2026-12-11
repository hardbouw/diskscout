# Disk Scout

Disk Scout is a small app for finding large files and folders. On the Mac it comes as a native SwiftUI app and as the original web version (a local Python server with a browser interface). There's also a native Linux app in [`linux/`](linux/) and an Android version in [`android/`](android/). Nothing is uploaded. The web and Linux versions are read-only. The native Mac app and the Android app are also dual-pane file managers that copy, move and rename files and make new folders (they replace FileCopier; see [`android/README.md`](android/README.md) for Android). The Android app also has a large file finder and a duplicate finder with delete, and an About tab.

## Run it

### Native Mac app (recommended)

```sh
macos/build.sh
```

This compiles the native SwiftUI app in [`macos/`](macos/) (it needs Xcode or the Command Line Tools) and installs **Disk Scout.app** in `~/Applications`, so you can open it from Spotlight, Launchpad or Finder. It doesn't need Python or a browser. Pass a folder to install it somewhere else, for example `macos/build.sh /Applications`. Run the script again after changing the Swift sources.

The app is signed ad hoc, not with a developer certificate. macOS may ask for access to folders such as Documents the first time it measures them. To measure protected folders such as Mail or Safari data, add Disk Scout under System Settings › Privacy & Security › Full Disk Access (use the **Allow Full Disk Access…** link in the app). After a rebuild, macOS may ask again.

Extras in the native app: a sidebar with mounted volumes, Finder icons, a Modified column, right-click **Show in Finder**, **Copy Path** and **Calculate Size**, double-click to open files, and Go/Sizes menus with shortcuts (`⌘[` `⌘]` back/forward, `⌘↑` enclosing folder, `⌘K` calculate, `⇧⌘K` recalculate everything). Sizes use decimal units, as Finder does.

#### Dual-pane file manager (Mac app)

The Mac app includes everything from the retired **FileCopier** app (its copy engine and copy queue were merged in on 2026-12-06).

- **View › Dual Pane** (`⇧⌘2`, or the split button in the toolbar) shows two folders side by side. The active pane has a green bar along its top; click a pane, or press `Tab` (or `⌃Tab`), to switch. The sidebar, toolbar and Go menu act on the active pane. **File › Swap Panes** (`⌘U`) swaps the two folders, and **View › Show Same Folder in Other Pane** (`⌥⌘=`) lines them up.
- **File › Copy to Other Pane** (`F5`) and **Move to Other Pane** (`F6`), the toolbar arrows, or right-click. **Drag and drop** works between the panes and with Finder both ways; hold `⌘` while dropping to move. **Edit › Copy** and **Paste** (`⌘C`, `⌘V`) work with Finder's clipboard; pasting into the same folder makes duplicates, as in Finder.
- **Copy queue** (View › Copy Queue, `⌥⌘J`): every copy or move becomes a job that runs in turn, with progress, speed and time left, and the status of every file (filter by Remaining, Copied or Issues). **Pause** stops between chunks; **Retry Failed Items** puts failed or cancelled files back in line; quitting asks first while work is left. When the panel is hidden, a bar under the panes shows the running job.
- **If an item exists** (File menu or the queue panel): **Ask Each Time** (default), **Skip Existing**, **Replace Existing** or **Keep Both**. Folders with the same name are always merged and the choice applies to the files inside; Keep Both on a folder copies it under a new name (`Photos 2`). Replace overwrites the existing file.
- Copies are written under a hidden temporary name and renamed into place only when complete, so a stopped copy never leaves a half-written file. On the same APFS volume files are cloned (instant, no extra space). Moves on one volume are a single rename; across volumes the original is removed only after its copy is in place. Free space is checked before starting, and the Mac doesn't sleep while a job runs.
- **New Folder…** (`⇧⌘N`, or the folder-plus button in the toolbar), **Rename…** (`F2`) and **Move to Trash** (`⌘⌫`). `Return` opens the selection, `⌫` goes to the enclosing folder, **Go › Go to Folder…** (`⇧⌘G`) takes a typed path (`~` works), and **View › Hidden Files** (`⇧⌘.`) hides or shows names starting with a dot, per pane. Desktop, Documents, Downloads and Applications are in the sidebar and the Go menu.
- Panes refresh by themselves when files change, in Disk Scout or in Finder, and remembered folder sizes are carried along with copied, moved and renamed folders.
- On most Macs the function keys need `fn` (`fn F5`) unless *Use F1, F2, etc. keys as standard function keys* is on in System Settings › Keyboard.

### Native Linux app

```sh
linux/install.sh
```

This builds the GTK 4 / libadwaita app in [`linux/`](linux/) and installs it for your user under `~/.local`, so **Disk Scout** appears in the GNOME app grid. It needs Rust and the GTK 4 and libadwaita development packages; [`linux/README.md`](linux/README.md) has the one-line `dnf` and `apt` commands, the Flatpak build for other distros, and `linux/uninstall.sh`. No administrator access is needed, and the app never asks for it: folders that belong to other users or the system are counted as unreadable.

The Linux app has the same features as the Mac app, with **Show in Files** instead of Show in Finder, the Go and Sizes items in the main menu (**☰**), and Ctrl in place of ⌘ (`Alt+←` `Alt+→` back/forward, `Alt+↑` enclosing folder, `Ctrl+K` calculate, `Ctrl+Shift+K` recalculate everything, `Ctrl+?` for all shortcuts). Remembered sizes are kept in `~/.cache/diskscout/sizes.json`, in the same format as the Mac app's.

### Web version

The original browser version still works and shares the same remembered sizes:

```sh
python3 app.py
```

It opens at <http://127.0.0.1:8765>. Press `Ctrl+C` to stop it. Options: `--port 9000`, `--no-browser`, and `--background` (quiet, and stops after 20 idle minutes).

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
- **On Linux**, scans stay on one filesystem but do cross into its other mounts, so **Computer** includes `/home` when it's a btrfs subvolume of the same disk (as on Fedora). Virtual filesystems such as `/proc`, `/sys` and `/tmp` show as **Not on disk**, other partitions and drives (such as `/boot`) as **Other drive**, and bind mounts as **Shown twice**; none of these are counted. Symbolic links aren't followed, but each link's own space is counted, as `du` does. Totals match `du`; on btrfs, compressed and reflinked files count at their uncompressed size, and snapshots inside a scanned folder are counted in full.

The web version's server binds only to `127.0.0.1`, rejects requests from other websites, and uses Python's standard library; no packages or administrator access are required. If macOS asks for access to a protected location, grant it only if you want to inspect that location.

## About page

Every version has the same About page (support, other apps, contact, changelog, open-source licences), built from the shared AboutKit project in `../AboutKit`: on the Mac it's **Disk Scout › About Disk Scout**, on Linux **About Disk Scout** in the main menu, on Android the **About** tab and in the web version the **About** button at the top. Disk Scout's changelog and licences are in [`about-page.json`](about-page.json); after changing it, run `python3 -I "../AboutKit/tools/aboutkit.py" sync` from the repo root (Android picks it up when it's built). The licence texts it links are in [`licenses/`](licenses/).

## Changes across versions

Every bug fix, feature and change is logged in [PLATFORM_LOG.md](PLATFORM_LOG.md), in the same commit as the code, so that it reaches every version it applies to. Before working on a version, read its open entries. When you change one version, mark the others `?`, then check each against that version's code: `todo`, ✓ with the commit subject, or `n/a` with the reason. Many changes are unique to one platform, so don't assume either way.

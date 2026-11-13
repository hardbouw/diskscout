# Disk Scout

Disk Scout is a small, read-only app for finding large files and folders on your Mac. It comes as a native SwiftUI app and as the original web version (a local Python server with a browser interface). Nothing is uploaded, and neither version can delete or modify files. An Android version is in [`android/`](android/).

## Run it

### Native Mac app (recommended)

```sh
macos/build.sh
```

This compiles the native SwiftUI app in [`macos/`](macos/) (it needs Xcode or the Command Line Tools) and installs **Disk Scout.app** in `~/Applications`, so you can open it from Spotlight, Launchpad or Finder. It doesn't need Python or a browser. Pass a folder to install it somewhere else, for example `macos/build.sh /Applications`. Run the script again after changing the Swift sources.

The app is signed ad hoc, not with a developer certificate. macOS may ask for access to folders such as Documents the first time it measures them. To measure protected folders such as Mail or Safari data, add Disk Scout under System Settings › Privacy & Security › Full Disk Access (use the **Allow Full Disk Access…** link in the app). After a rebuild, macOS may ask again.

Extras in the native app: a sidebar with mounted volumes, Finder icons, a Modified column, right-click **Show in Finder**, **Copy Path** and **Calculate Size**, double-click to open files, and Go/Sizes menus with shortcuts (`⌘[` `⌘]` back/forward, `⌘↑` enclosing folder, `⌘K` calculate, `⇧⌘K` recalculate everything). Sizes use decimal units, as Finder does.

### Web version

The original browser version still works and shares the same remembered sizes:

```sh
python3 app.py
```

It opens at <http://127.0.0.1:8765>. Press `Ctrl+C` to stop it. Options: `--port 9000`, `--no-browser`, and `--background` (quiet, and stops after 20 idle minutes).

## Use it

- Start in **Home**, or jump to **Computer** or a volume (the sidebar in the Mac app, **Go to…** on the web).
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

The web version's server binds only to `127.0.0.1`, rejects requests from other websites, and uses Python's standard library; no packages or administrator access are required. If macOS asks for access to a protected location, grant it only if you want to inspect that location.

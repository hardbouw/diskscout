# Platform log

One list of every bug fix, new feature and change, so that each one reaches every Disk Scout version it applies to (Hardus, 2026-11-13). A bug found in the Linux app may also live in the Mac app's scanner; a feature added on Android may be missing from the web version. Many changes are unique to one platform, so every other platform is **checked**, not assumed: an entry stays open until each column has a final answer.

This file is not a plan: it is committed with the code it describes. [LINUX_PLAN.md](LINUX_PLAN.md) and the per-app READMEs describe designs and intended differences; this log tracks single changes.

## Rules (all agents, every code session)

1. **Before you start**, read the open entries for each version you will touch, and do what they owe that version when it is inside your requested scope. Don't start out-of-scope work because of this log; just leave the entry open.
2. **When you fix a bug or add or change a feature in any version**, add an entry (or update the existing one) in the same commit: your version's column gets ✓ and the commit subject; every other column gets `?` until someone checks it.
3. **Checking a column** means reading that version's code (or running it) and writing the answer:

   | Mark | Meaning |
   | --- | --- |
   | `?` | Not checked yet (a note may say what's left to check) |
   | `todo` | Checked: this version needs the change and doesn't have it |
   | ✓ `subject` | Done, with the commit subject (`git log --grep`) |
   | `n/a: why` | Checked: doesn't apply here, with the reason and a file reference |

4. **Close** an entry when no column is `?` or `todo`: move it to Closed. Keep only the last 30 closed entries; older ones are in Git history.
5. A new version gets a new column; mark it `?` on every open entry. (Windows was added this way on 2026-11-17.)

Columns: **Mac** (`macos/`, SwiftUI) · **Web** (`app.py` and `web/` on the Mac) · **Android** (`android/`) · **Linux** (`linux/`, GTK) · **Windows** (`windows/webview2/`: a WebView2 window around `app.py`, `winfs.py` and `web/`, running on Windows, until the native app in `windows/` replaces it; see [WINDOWS_PLAN.md](WINDOWS_PLAN.md)). Web and Windows share code, so a change to `app.py` or `web/` is checked in both columns: Windows uses `winfs.py` instead of the scandir code in `app.py` for reading folders.

## Open

| ID | Date | Kind | Change | Found / made on | Mac | Web | Android | Linux | Windows |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| PL-005 | 2026-11-17 | feature | Windows version: a WebView2 window (`windows/`) that starts `app.py` and stops it on close (`--exit-with`). `app.py` runs on Windows: folders read with file IDs (`winfs.py`) so hard links count once, sizes are allocated bytes, links and junctions not followed, drives as locations, Show in Explorer, cache in `%LOCALAPPDATA%\DiskScout`. Shared changes: the server now sends the path bar (`crumbs`), and the page takes "Finder"/"macOS" wording from `/api/roots` | Windows | n/a: Windows only; the Mac app has its own scanner and UI (`macos/Sources/`) | `?` run `python3 app.py` on a Mac: path bar, Go up, Show in Finder, the "macOS couldn't read" note and the free-space bar (now `shutil.disk_usage`) should behave as before | n/a: Windows only | n/a: Windows only | ✓ `Add the Windows app (WebView2 window around the web version)` |
| PL-002 | 2026-11-13 | bug | Symbolic links were skipped entirely, so their own blocks weren't counted and totals came out below `du` (btrfs gives every link 4 kB: 409 MB on Fedora's `/`) | Linux | `?` the scanner skips links (`Scanner.swift`, `case S_IFLNK: return`); compare a total with `du -sk` on a Mac to see whether APFS gives links blocks | `?` same skip in `app.py` `read_directory`; same Mac check | `?` `ScanManager.kt` skips links; short ext4/f2fs links use no blocks, so check against `du` on a device | ✓ `Add the native Linux app (GTK 4 + libadwaita) and Flatpak` | n/a: NTFS keeps a link's or junction's target in its file record, so links have no clusters to count (`winfs.list_entries` reports 0 allocated, e.g. `Application Data`) |

## Closed

| ID | Date | Kind | Change | Found / made on | Mac | Web | Android | Linux | Windows |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| PL-004 | 2026-11-13 | bug | Two cache saves at once (the scan finishing while the app quits) could write the same `.tmp` file | Linux | n/a: `Data.write(options: .atomic)` uses its own temporary file (`Scanner.swift`) | n/a: saved only from the single scan worker (`app.py`, `max_workers=1`) | n/a: saved only from the single-threaded scan scope (`ScanManager.kt`, `limitedParallelism(1)`) | ✓ `Add the native Linux app (GTK 4 + libadwaita) and Flatpak` | n/a: same as Web (`app.py`, `max_workers=1`) |
| PL-003 | 2026-11-13 | bug | Subfolders a scan won't enter (`/proc`, `/sys`, other drives) never got a size: they showed "Waiting…" and auto-calculate rescanned on every visit. Now labelled Not on disk, Other drive or Shown twice | Linux | n/a: the shown folder's own subfolders are always scanned, even on other volumes (the root frame has no device check, `Scanner.swift` `run`), so none stay missing | n/a: same in `app.py` (the root frame's device is `None`) | n/a: browsing stays inside one storage volume, which has no mounts inside it (`FilesViewModel.kt`) | ✓ `Add the native Linux app (GTK 4 + libadwaita) and Flatpak` | n/a: folders a scan won't enter are links and junctions, which are listed as links (↗), not folders, so no folder waits for a size (`winfs.entry_kind`) |
| PL-001 | 2026-11-13 | feature | Native Linux app: GTK 4 and libadwaita, mount boundaries from `/proc/self/mountinfo` (btrfs subvolumes counted with their disk), user install script and Flatpak | Linux | n/a: Linux only | n/a: Linux only | n/a: Linux only | ✓ `Add the native Linux app (GTK 4 + libadwaita) and Flatpak` | n/a: Linux only |

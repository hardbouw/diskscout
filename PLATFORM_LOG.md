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
5. A new version (for example Windows) gets a new column; mark it `?` on every open entry.

Columns: **Mac** (`macos/`, SwiftUI) · **Web** (`app.py` and `web/`, Mac only) · **Android** (`android/`) · **Linux** (`linux/`, GTK). There is no Windows version yet.

## Open

| ID | Date | Kind | Change | Found / made on | Mac | Web | Android | Linux |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| PL-008 | 2026-12-08 | bug | The size cache could be saved before it was read in a session (a delete from Clean up, before any folder was listed), replacing `sizes.json` with an empty cache; and saves from different threads (scan, copy queue, rename, delete) shared one `.tmp` file. Now every save and parent-total update reads the cache first, and saves run one at a time. Corrects PL-004's Android note: the copy queue and renames also save, on other threads | Android audit (`Audits/android-audit-2026-12-08.md`) | `?` check whether anything can save before the cache is loaded | `?` same check in `app.py` | ✓ `Android: large file and duplicate finders with delete, About tab, audit fixes` | `?` same check |
| PL-006 | 2026-12-08 | feature | Clean up: large file finder (10 MB–1 GB, biggest 500) and duplicate finder (size, then SHA-256 of both ends, then of the whole file), in this folder, folder + subfolders or the whole phone, with a folder browser; delete with confirmation, never every copy of a duplicate set, skips files changed since the search; remembered sizes adjusted | Android | `?` | `?` read-only by design (README); decide whether it should find duplicates without deleting | ✓ `Android: large file and duplicate finders with delete, About tab, audit fixes` | `?` read-only by design |
| PL-005 | 2026-12-06 | feature | Dual-pane file manager, merged with the retired FileCopier app: two panes; copy/move (F5/F6) through FileCopier's queue (byte progress, speed, pause, retry, folder merge, temp-file copies, free-space check); If an Item Exists setting with Ask Each Time; drag and drop with Finder; Copy/Paste files; New Folder, Rename, Trash; Swap Panes, Go to Folder, hidden-files toggle; panes refresh on file changes and clear while a new folder loads. Ends the "read-only" promise for this version only | Mac | ✓ `Merge FileCopier into the Mac app as a dual-pane file manager` | `?` read-only by design (README); decide whether the web version should get file operations | ✓ `Make the Android app a dual-pane file manager with FileCopier's copy queue` (no drag and drop or Trash on Android: shared storage has no trash, and there is no Finder) | `?` read-only by design; GTK `GtkDragSource`/`GtkDropTarget` and `Gio.File.copy_async` would cover it |
| PL-002 | 2026-11-13 | bug | Symbolic links were skipped entirely, so their own blocks weren't counted and totals came out below `du` (btrfs gives every link 4 kB: 409 MB on Fedora's `/`) | Linux | `?` the scanner skips links (`Scanner.swift`, `case S_IFLNK: return`); compare a total with `du -sk` on a Mac to see whether APFS gives links blocks | `?` same skip in `app.py` `read_directory`; same Mac check | `?` `ScanManager.kt` skips links; short ext4/f2fs links use no blocks, so check against `du` on a device | ✓ `Add the native Linux app (GTK 4 + libadwaita) and Flatpak` |

## Closed

| ID | Date | Kind | Change | Found / made on | Mac | Web | Android | Linux |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| PL-009 | 2026-12-23 | feature | The About page's apps list links to each free app's GitHub page (synced from AboutKit), and Linux has a Fedora RPM (`linux/packaging/build-rpm.sh`) | All | ✓ `Release Disk Scout 1.2.1 (Android), 3.0.1 (Mac) and the first Fedora RPM` | ✓ same commit | ✓ same commit | ✓ same commit |
| PL-007 | 2026-12-08 | feature | About tab: note, "I love this app", donate badge, sponsors by tier, the free apps and the apps for businesses as small icons, contact, "Made by AI" (Claude), open-source licences with the Apache 2.0 text, pinned "Need help with a custom app?" line; links open outside the app. Header's "LOCAL · NO INTERNET" notice removed. 2026-12-10: replaced on every platform by the shared AboutKit page (`../AboutKit`, content in `about-page.json`) | Android | ✓ `Use the shared AboutKit About page on every platform` (app menu › About Disk Scout) | ✓ `Use the shared AboutKit About page on every platform` (About button) | ✓ `Android: large file and duplicate finders with delete, About tab, audit fixes`; AboutKit module: ✓ `Use the shared AboutKit About page on every platform` | ✓ `Use the shared AboutKit About page on every platform` (menu › About Disk Scout, replacing the libadwaita About dialog) |
| PL-004 | 2026-11-13 | bug | Two cache saves at once (the scan finishing while the app quits) could write the same `.tmp` file | Linux | n/a: `Data.write(options: .atomic)` uses its own temporary file (`Scanner.swift`) | n/a: saved only from the single scan worker (`app.py`, `max_workers=1`) | n/a: saved only from the single-threaded scan scope (`ScanManager.kt`, `limitedParallelism(1)`) | ✓ `Add the native Linux app (GTK 4 + libadwaita) and Flatpak` |
| PL-003 | 2026-11-13 | bug | Subfolders a scan won't enter (`/proc`, `/sys`, other drives) never got a size: they showed "Waiting…" and auto-calculate rescanned on every visit. Now labelled Not on disk, Other drive or Shown twice | Linux | n/a: the shown folder's own subfolders are always scanned, even on other volumes (the root frame has no device check, `Scanner.swift` `run`), so none stay missing | n/a: same in `app.py` (the root frame's device is `None`) | n/a: browsing stays inside one storage volume, which has no mounts inside it (`FilesViewModel.kt`) | ✓ `Add the native Linux app (GTK 4 + libadwaita) and Flatpak` |
| PL-001 | 2026-11-13 | feature | Native Linux app: GTK 4 and libadwaita, mount boundaries from `/proc/self/mountinfo` (btrfs subvolumes counted with their disk), user install script and Flatpak | Linux | n/a: Linux only | n/a: Linux only | n/a: Linux only | ✓ `Add the native Linux app (GTK 4 + libadwaita) and Flatpak` |

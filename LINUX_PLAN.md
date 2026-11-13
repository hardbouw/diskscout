# Disk Scout for Linux — plan

A native Linux sibling of the Mac app in [`macos/`](macos/): the same read-only browser with folder sizes, remembered totals, depth, auto-calculate and one background calculation at a time. Like the other versions it never deletes, moves or uploads anything.

## Decisions

These follow the choices made for ReaderDeck's Linux port.

| Topic | Choice |
| --- | --- |
| Target | Fedora 45 Workstation, GNOME on Wayland, x86_64 (this machine). Personal use. |
| Language and UI | Rust with GTK 4 and libadwaita (`gtk4-rs`, `libadwaita-rs`). |
| Version ceiling | Nothing newer than **libadwaita 1.5 / GTK 4.14**, so it also builds on Ubuntu LTS and Debian stable. The host has GTK 4.24 and libadwaita 1.10; the crate feature flags pin the ceiling (`gtk4 = { features = ["v4_14"] }`, `libadwaita = { features = ["v1_5"] }`). |
| Other distros | Flatpak on the GNOME runtime (milestone L6). |
| Folder | New `linux/` folder at the repo root, next to `macos/` and `android/`. |
| Elevated access | None. The app runs as the user and never asks for root; folders it can't read are counted and reported, as on the Mac. |

## What carries over from the Mac app

The Mac sources are the model. Each Swift part has a Rust counterpart:

| Mac (`macos/Sources/`) | Linux (`linux/src/`) | Notes |
| --- | --- | --- |
| `Scanner.swift`: `forEachItem`, `diskBytes`, path helpers | `fsutil.rs` | `openat`/`fstatat(AT_SYMLINK_NOFOLLOW)` through the `rustix` crate. Disk usage is `st_blocks * 512`, as on the Mac. |
| `Scanner.swift`: `SizeCache` | `cache.rs` | Same JSON format (`{"version":1,"entries":{parent:{name:[bytes,at]}}}`), same 30-day expiry, same `adjustAncestors`. File moves to `$XDG_CACHE_HOME/diskscout/sizes.json` (normally `~/.cache/diskscout/sizes.json`). Saved atomically (write then rename). |
| `Scanner.swift`: `ScanJob`, `ScanSnapshot` | `scan.rs` | Same depth-first walk with an explicit stack, hard links counted once, symlinks not followed, 15-minute reuse for automatic scans, cancel flag, snapshot behind a mutex. Runs on one `std::thread` worker. Volume boundaries change for Linux; see below. |
| `AppModel.swift` | `model.rs` | Navigation history, `listDirectory`, auto-calculate, polling the job every 0.4 s with `glib::timeout_add_local`, status text and size labels word for word. |
| `Views.swift`, `DiskScoutApp.swift` | `window.rs`, `table.rs`, `sidebar.rs`, `main.rs` | See "Window" below. |
| `UserDefaults` (`autoCalculate`, `depth`, `lastPath`) | `settings.rs` | A small JSON file at `$XDG_CONFIG_HOME/diskscout/settings.json`. GSettings would need schemas compiled into the install and the Flatpak, which isn't worth it for three values. |

The scanner, cache, path helpers and status wording have no GTK dependency, so they're unit-tested on their own (`cargo test`), like ReaderDeck's engine.

## Linux differences

### Volume boundaries (the main one)

The Mac app and the web version stay on the starting folder's device (`st_dev`) and skip `/System/Volumes/Data`. On Linux that rule is wrong in both directions:

- **btrfs subvolumes have their own device numbers.** On this machine `/` (dev 39) and `/home` (dev 53) are subvolumes of the same btrfs filesystem (`/dev/sda3`, same UUID), and `/var/lib/machines` (dev 56) is a nested subvolume that isn't even a mount. Comparing `st_dev` would leave `/home` and `/var/lib/machines` out of a **Computer** scan.
- **Pseudo-filesystems** (`/proc`, `/sys`, `/dev`, `/run`, `tmpfs`, `cgroup`), snap's squashfs images and FUSE mounts (`/run/user/1000/gvfs`, `/run/user/1000/doc`) must never be walked: they're huge, virtual or slow, or they double count.

Rule for Linux:

1. Read `/proc/self/mountinfo` at the start of each scan. A directory is a mount boundary only if it's listed there; a change of `st_dev` alone (a nested subvolume) is not a boundary.
2. Cross a mount only when it's the **same filesystem** as where the scan started (same source device and filesystem type, so the same btrfs filesystem). So **Computer** includes `/home`, but not `/boot`, `/boot/efi`, USB drives or network shares.
3. Never cross into `proc`, `sysfs`, `devtmpfs`, `devpts`, `tmpfs`, `cgroup2`, `squashfs`, `overlay`, `fuse.*`, `autofs`, `nfs`/`cifs`/`smb3`, or any other filesystem without a real block device.
4. Bind mounts that show a folder already inside the same filesystem (mountinfo root isn't `/`, e.g. `/dev/sda3[/home]` is fine but a second bind of the same subtree is not) are skipped, so the same bytes aren't counted twice.
5. Opening a folder on another drive (from the sidebar) scans that drive on its own, with the same rules.

btrfs snapshots inside a scanned tree (for example a snapper `.snapshots` folder) would be counted at full size even though they share data; there are none on this machine. The README will mention it, and v1 doesn't try to detect them.

### Sizes on btrfs

`st_blocks` on btrfs is the file's allocated size before compression, and reflinked copies each count in full. The numbers match `du`, not `compsize`. The README's "How sizes are counted" section will say so.

Symbolic links are never followed, but their own blocks are counted, as `du` counts them. The Mac app skips links entirely, which on APFS makes no difference. btrfs, though, reports 4 kB per link: on this machine Flatpak's 64,941 links in `/var/lib/flatpak` take 266 MB, which the Mac rule would leave out. The volume bar uses `statvfs` (`f_blocks`, `f_bavail`), which matches GNOME Disks and Files.

### Access

There's no Full Disk Access to grant. Folders such as `/root`, `/var/lib/...` and other users' homes simply aren't readable by the user. The Mac's "Allow Full Disk Access…" link becomes a plain note: "Some folders belong to other users or the system and can't be read without administrator rights. They're counted as unreadable." No `pkexec`, no root helper.

### Desktop integration

| Mac | Linux |
| --- | --- |
| `NSWorkspace.open` (double-click a file) | `gtk::FileLauncher::launch` (GTK 4.10), which goes through the OpenURI portal under Flatpak |
| Show in Finder | **Show in Files**: `gtk::FileLauncher::open_containing_folder`, which uses `org.freedesktop.FileManager1` (present on this machine) |
| Copy Path | `gdk::Clipboard::set_text` |
| Finder icons | `gio::content_type_guess` → `gio::content_type_get_symbolic_icon`, cached per content type |
| Mounted volumes and mount/unmount notifications | `gio::VolumeMonitor` (`mount-added`/`mount-removed`), skipping shadowed and non-local mounts |
| `ByteCountFormatter` (decimal, Finder style) | `glib::format_size`, which also uses decimal units, so the numbers match GNOME Files |
| Sidebar "Home", "Computer" | Same: Home (`$HOME`), Computer (`/`), then mounted drives |

## Window

A single `adw::ApplicationWindow` (app ID `za.co.hbit.DiskScout`), default 1080 × 700, minimum 780 × 460, laid out like the Mac app:

- **Sidebar** (`adw::NavigationSplitView`, collapses on narrow windows): Locations (Home, Computer), Drives (removable and other mounted filesystems), and a free/total bar for the current folder's filesystem.
- **Header bar**: Back, Forward, Enclosing Folder, Refresh, the folder name and total as the title, the **Calculate Sizes / Stop / Recalculate** button, and the main menu. *(Changed while building: **Auto-calculate** and **Depth** moved into the main menu as a check item and a radio submenu. With them in the header bar it couldn't fit a 360 px window.)*
- **Table**: `gtk::ColumnView` with Name (icon + name), Size, % of Folder (a bar plus percentage), and Modified. Click a heading to sort; Size, descending, is the default. Multiple selection. Double-click or Enter opens.
- **Right-click menu**: Open / Open with Default App, Calculate Size of "…", Show in Files, Copy Path(s).
- **Status bar**: the same status text as the Mac app (calculating · items checked, "calculated 5 min ago", unreadable count) and the item count.
- **Empty and error states** with `adw::StatusPage`: empty folder, couldn't open folder.
- **Main menu** (☰, since GNOME has no menu bar) holds the Mac's Go and Sizes menus: Home, Computer, Recalculate Everything Here, Auto-calculate, Depth, Forget Remembered Sizes, Keyboard Shortcuts, About.
- **Folders a scan won't count** get a label in the Size column instead of "Not calculated": **Not on disk** (virtual filesystems such as `/proc` and `/tmp`), **Other drive** (such as `/boot`), and **Shown twice** (bind mounts). Each has a tooltip explaining why. They don't count as missing sizes, so auto-calculate doesn't keep rescanning **Computer**. *(Added while building L3.)*
- **Narrow windows**: below 640 sp the sidebar folds away; below 520 sp the volume gauge, the % of Folder and Modified columns, and the Refresh and Enclosing Folder buttons are hidden, and Calculate becomes an icon. The window works down to 360 px.

Keyboard shortcuts are the Mac ones with Ctrl for ⌘, plus the GNOME defaults:

| Action | Shortcut |
| --- | --- |
| Back / Forward | `Alt+←` / `Alt+→` (also `Ctrl+[` / `Ctrl+]`) |
| Enclosing folder | `Alt+↑` (also `Ctrl+↑`) |
| Home / Computer | `Alt+Home` / `Ctrl+Shift+C` |
| Refresh | `Ctrl+R` / `F5` |
| Calculate / Stop | `Ctrl+K` |
| Recalculate everything here | `Ctrl+Shift+K` |
| Shortcuts window | `Ctrl+?` |
| Quit | `Ctrl+Q` |

Dark mode, accent colour and fractional scaling come from libadwaita automatically. The app icon is `macos/AppIcon.svg` adapted to a GNOME-style icon plus a symbolic version.

## Milestones

Progress: **L0–L7 are done** (2026-11-13); see the notes under each milestone. L1: 24 tests pass. `scan-check` matches `du` on `~` (6.21 GB, within 0.005%) and on `/` (32.05 GB against 32.10 GB for `du -sx /` plus `/home`, within 0.13%). The **Computer** scan takes about 6 s for 622,000 items, with 118 folders unreadable as a normal user.

**L0 – Project setup.** `linux/Cargo.toml`, the crate layout above, `linux/README.md`, `.gitignore` entries for `linux/target/`, and a desktop file and metainfo stubs. Done when an empty window opens with `cargo run`.

**L1 – Core port.** `fsutil.rs`, `cache.rs`, `scan.rs`, the mountinfo parser and the boundary rule, the settings file, and the formatting helpers (`formatAge`, status text). Tests use temporary folder trees: hard links counted once, symlinks skipped, depth limits what's remembered, 15-minute reuse, cancel, ancestor adjustment, 30-day expiry, a cache file round trip, and mountinfo parsing against saved samples (this machine's btrfs layout, a plain ext4 layout, and one with bind mounts and snaps). Done when `cargo test` passes and a command-line check (`cargo run --bin scan-check -- <path>`) gives totals within 1% of `du -sx --block-size=1` on `~`. On `/`, the total has to equal `du` over `/` plus `/home` and the nested subvolumes, run as the same user.

**L2 – Main window.** Window, sidebar, header bar, table with sorting, folder listing on a background thread, navigation history, opening files, Show in Files, Copy Path, icons, the volume bar, drives appearing and disappearing, and remembering the last folder.
*Done.* Checked with window captures (`DISKSCOUT_SCREENSHOT`): Home, Computer in dark mode, an unreadable folder (`/root`), and navigation by double-click and history.

**L3 – Calculating.** Calculate / Stop, Recalculate, Calculate Size of one folder, auto-calculate, depth, live sizes during a scan ("Scanning…", "Waiting…"), status text, the unreadable-items note, Forget Remembered Sizes, and saving the cache on quit (`Ctrl+Q`, closing the window, and `SIGTERM`).
*Done.* Auto-calculate starts on its own, rows show "Scanning…" and "Waiting…" and re-sort as sizes arrive, and a `SIGTERM` to the running app quits it and saves the cache. **Computer** in the release build: 36.3 GB with `/boot` shown as Other drive and `/proc`, `/sys`, `/dev`, `/run` and `/tmp` as Not on disk.

**L4 – Polish.** Keyboard shortcuts and the shortcuts window, About dialog, empty and error pages, narrow-window layout, keyboard-only use, and the screen reader names for the table columns and buttons. Check performance on `/`: the table stays responsive while a scan runs.
*Done.* The shortcuts window (Ctrl+?) and About dialog work. The table gets keyboard focus when a folder opens, Shift+F10 or the Menu key opens the context menu, icon buttons have accessible names, and the size bars are hidden from screen readers because the label next to them says the same. The scan runs on its own thread and the window polls it every 0.4 s, so the table stays responsive.

**L5 – Install.** `linux/install.sh`: a release build installed to `~/.local/bin/diskscout`, the desktop file, metainfo and icons under `~/.local/share`, and `update-desktop-database`. `linux/uninstall.sh` removes them. The app then appears in GNOME's app grid.
*Done.* The desktop file passes `desktop-file-validate`. `appstreamcli validate` reports only the missing homepage, since the repo is private. Launching the installed desktop file starts the app.

**L6 – Flatpak.** `linux/flatpak/za.co.hbit.DiskScout.yml` on GNOME 50 (above the 1.5/4.14 ceiling and supported by Flathub) with the rust-stable extension for freedesktop 25.08, and `linux/flatpak/build.sh`, which installs it for the user and writes a single-file bundle. Permissions: `--filesystem=host:ro`, Wayland and fallback X11, and `org.freedesktop.FileManager1` for Show in Files. The build module has network access so cargo can fetch the crates in `Cargo.lock` (`--locked`). This is fine for personal use; a Flathub submission would vendor them with `flatpak-cargo-generator` instead.
The plan was to map **Computer** to the host's layout under `/run/host`. That was dropped: under Flatpak, `/` is the sandbox's own, and `/run/host` only exposes parts of the host, so a Computer total would be wrong. In the Flatpak, **Computer** is hidden from the sidebar, the menu, the shortcuts and the path bar. Home and drives work as in the native app.
*Done.* The Flatpak builds and runs on Fedora 45. It scans Home and saves its sizes and settings under `~/.var/app/za.co.hbit.DiskScout/`. The bundle is 354 kB and links only against the GNOME runtime. It hasn't been run on a second distro yet: that needs a VM with a desktop, and is left for a manual check. The native build does build and pass its tests on Ubuntu 24.04 (see L7).

**L7 – Documentation.** Update the top-level `README.md`: Linux in the intro, a "Native Linux app" section under "Run it", and the Linux size and boundary rules under "How sizes are counted". Write `linux/README.md` with build, install, Flatpak and the version ceiling.
*Done.* Both READMEs are updated. The Ubuntu 24.04 claim was checked in a podman container: with GTK 4.14.5 and libadwaita 1.5.0 the release build works and all 25 tests pass.

## Out of scope for v1

- Deleting, moving or cleaning anything (all versions are read-only).
- Running as root or a privileged helper.
- Detecting btrfs snapshots and shared extents (`compsize`-style sizes).
- The Android app's Overview and Apps tabs. Per-package sizes (Flatpak, RPM) could be a later idea, but the Mac app doesn't have them either.
- **Computer** inside the Flatpak. The sandbox's `/` isn't the host's, so the Flatpak shows Home and drives only; the native install covers the whole system.
- Making the web version (`app.py`) work on Linux. It uses `~/Library/Caches` and `open -R`, and shares its cache only with the Mac app. That would be a separate small change if wanted.

## Fedora host setup

Already installed (from the MailDeck setup): Rust/cargo 1.99.1, GTK 4.24.1, libadwaita 1.10, flatpak-builder. For the Flatpak only, add the Flathub user remote (Fedora's system Flathub remote is filtered) and the GNOME 50 SDK, which is built on freedesktop 25.08:

```
! flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo && flatpak install --user -y flathub org.gnome.Platform//50 org.gnome.Sdk//50 org.freedesktop.Sdk.Extension.rust-stable//25.08
```

L1's comparison against `du` uses coreutils, which is already installed.

# Disk Scout for Linux

The native Linux version of Disk Scout, in Rust with GTK 4 and libadwaita. It's the Linux sibling of the Mac app in [`../macos/`](../macos/): the same read-only browser for folders and their sizes, with remembered totals, depth, auto-calculate, and one calculation at a time in the background. It never deletes, moves or uploads anything, and never asks for administrator rights.

The design and the decisions behind it are in [`../LINUX_PLAN.md`](../LINUX_PLAN.md).

## Install

Install the build tools once. On Fedora:

```sh
sudo dnf install -y cargo rust gtk4-devel libadwaita-devel
```

On Ubuntu 24.04 or newer, or Debian 13 or newer, install Rust from [rustup.rs](https://rustup.rs) (the distro's Rust is too old), then:

```sh
sudo apt install build-essential pkg-config libgtk-4-dev libadwaita-1-dev
```

Then build and install for your user:

```sh
linux/install.sh
```

This puts `diskscout` in `~/.local/bin` and adds the launcher, icon and metainfo under `~/.local/share`, so **Disk Scout** appears in the app grid. Run it again after changing the sources. `linux/uninstall.sh` removes it; your remembered sizes and settings stay in `~/.cache/diskscout` and `~/.config/diskscout`.

The code uses nothing newer than GTK 4.14 and libadwaita 1.5, pinned through the crate features in `Cargo.toml`. That's what Ubuntu 24.04 LTS ships, and the app builds and passes its tests there.

### Flatpak

For other distros, or to keep the app sandboxed:

```sh
flatpak install --user flathub org.gnome.Platform//50 org.gnome.Sdk//50 org.freedesktop.Sdk.Extension.rust-stable//25.08
linux/flatpak/build.sh
```

This installs the Flatpak for your user and writes `linux/flatpak/diskscout.flatpak`, a single file that installs on any distro with Flatpak (`flatpak install --user diskscout.flatpak`; it fetches the GNOME runtime from Flathub). It needs `flatpak-builder`.

The Flatpak has read-only access to your files. Inside the sandbox, `/` is the Flatpak's own, not your computer's, so the Flatpak shows **Home** and your drives but no **Computer**. To measure the whole system, use the native install. Its remembered sizes and settings live under `~/.var/app/za.co.hbit.DiskScout/`.

## Use it

- **Home**, **Computer** and mounted drives are in the sidebar. Click a path segment above the table to jump up.
- Double-click or press Enter to open a folder, or a file in its default app. Right-click (or Shift+F10) for **Calculate Size**, **Show in Files** and **Copy Path**.
- **Calculate Sizes** (Ctrl+K) works out the sizes of the folders shown; it becomes **Stop** while running and **Recalculate** when everything has a size. **Auto-calculate**, **Depth** and **Forget Remembered Sizes** are in the main menu (☰), with **Recalculate Everything Here** (Ctrl+Shift+K).
- Ctrl+? lists all keyboard shortcuts.
- In narrow windows the sidebar folds away (the back arrow at the top left shows it) and the % of Folder and Modified columns are hidden.

## How sizes are counted

- Disk usage is the allocated blocks (`st_blocks`), as `du` reports it, in decimal units as GNOME Files shows them.
- Symbolic links aren't followed, but each link's own blocks are counted (btrfs reports 4 kB per link). Hard-linked files are counted once.
- Mount boundaries come from `/proc/self/mountinfo`. A scan crosses into other mounts of the same filesystem, so **Computer** includes `/home` when it's a btrfs subvolume of the same disk. In the table, virtual filesystems (`/proc`, `/sys`, `/dev`, `/run`, `/tmp`, snaps, FUSE and network mounts) show as **Not on disk**, other partitions and drives as **Other drive**, and bind mounts of already-counted folders as **Shown twice**. None of these are added to the total. Open another drive to calculate it on its own.
- btrfs compression and shared extents aren't taken into account: totals match `du`, not `compsize`, and snapshots inside a scanned folder count in full.
- Folders you can't read (other users' homes, `/root`, parts of `/var`) are counted in the unreadable total in the status bar.

## Development

```sh
cd linux
cargo run            # run from the source tree
cargo test           # core tests: scanning, mounts, cache, wording
cargo clippy --all-targets
```

To compare totals with `du`:

```sh
cargo run --release --bin scan-check -- ~
du -sx --block-size=1 ~
```

`scan-check` uses a throwaway cache, so it doesn't change the app's remembered sizes.

`DISKSCOUT_SCREENSHOT=out.png cargo run` saves the window as a PNG after three seconds and quits, because GNOME doesn't let scripts take screenshots. `DISKSCOUT_SCREENSHOT_DELAY` (seconds) and `DISKSCOUT_SCREENSHOT_WIDTH` (pixels) adjust it.

Layout:

| File | What it holds |
| --- | --- |
| `src/fsutil.rs` | Reading folders (`openat`/`fstatat`), path helpers, `statvfs`, XDG folders |
| `src/mounts.rs` | Parsing mountinfo and deciding which mounts a scan crosses |
| `src/cache.rs` | Remembered sizes (same format as the Mac app and web version) |
| `src/scan.rs` | The folder-size calculation and the background scan thread |
| `src/listing.rs` | Listing one folder for the table |
| `src/status.rs`, `src/format.rs` | Status line, size labels and byte formatting |
| `src/settings.rs` | Auto-calculate, depth and last folder |
| `src/window.rs`, `src/entry_object.rs`, `src/main.rs` | The GTK window, table rows, menus and shortcuts |
| `src/bin/scan-check.rs` | Command-line total, for checking against `du` |
| `data/` | Desktop file, metainfo and icons |
| `install.sh`, `uninstall.sh` | Install into `~/.local` |
| `flatpak/` | Flatpak manifest and build script |

Files the app writes: `$XDG_CACHE_HOME/diskscout/sizes.json` (remembered sizes; entries older than 30 days are dropped) and `$XDG_CONFIG_HOME/diskscout/settings.json`.

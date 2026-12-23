# Disk Scout

Find what is using your disk space, on Mac, Windows, Linux, Android and in the browser.

## Description

Disk Scout shows the size of every folder and file so you can see where your storage has gone. The Mac and Android apps are also dual-pane file managers that copy and move files with a queue. The Android app adds a large file finder and a duplicate finder with delete. Nothing is uploaded; the Windows, Linux and web versions are read-only.

## Download

| Platform | Download | Version |
|---|---|---|
| Android 8+ | [DiskScout-1.2.1.apk](https://github.com/hardbouw/diskscout/releases/download/android-v1.2.1/DiskScout-1.2.1.apk) (1.6 MB) | 1.2.1 |
| macOS 14+ (Apple silicon) | [DiskScout-3.0.1-mac-arm64.zip](https://github.com/hardbouw/diskscout/releases/download/mac-v3.0.1/DiskScout-3.0.1-mac-arm64.zip) (1 MB) | 3.0.1 |
| Windows 10 or 11 (64-bit) | [DiskScout-0.1.0-windows-x64.exe](https://github.com/hardbouw/diskscout/releases/download/windows-v0.1.0/DiskScout-0.1.0-windows-x64.exe) (0.8 MB) | 0.1.0 |
| Windows 10 (32-bit) | [DiskScout-0.1.0-windows-x86.exe](https://github.com/hardbouw/diskscout/releases/download/windows-v0.1.0/DiskScout-0.1.0-windows-x86.exe) (0.8 MB) | 0.1.0 |
| Fedora 45 (x86_64) | [diskscout-0.1.0-20.fc45.x86_64.rpm](https://github.com/hardbouw/diskscout/releases/download/linux-v0.1.0/diskscout-0.1.0-20.fc45.x86_64.rpm) (0.6 MB) | 0.1.0 |
| Web | run locally with `python3 app.py` | – |

All builds are on the [releases page](https://github.com/hardbouw/diskscout/releases). The Mac app is not notarised, so macOS blocks it the first time: open it once, then choose **Open Anyway** under **System Settings → Privacy & Security**. The Windows app is one program file with nothing to install; it is not signed, so SmartScreen may warn the first time: choose **More info**, then **Run anyway**.

## Features

**Folder sizes (all versions)**
- Browse Home, Computer and mounted volumes with a size, a size bar and a modified date for each item; sort by size or name.
- **Calculate** folder sizes in the background, one calculation at a time, with progress and a Stop button.
- **Auto-calculate** (calculate when you open a folder that has no size yet) and **Depth** (how many levels of subfolders one calculation remembers).
- Sizes are remembered between sessions (entries older than 30 days are dropped); automatic calculations reuse subfolder totals from the last 15 minutes. **Recalculate** gives fresh numbers.
- Symbolic links are not followed, hard-linked files are counted once, and scans stay on one volume (on Linux, one filesystem, using `/proc/self/mountinfo`).

**Mac app (SwiftUI)**
- Sidebar with mounted volumes, Finder icons, **Show in Finder**, **Copy Path**, **Calculate Size**, and Go and Sizes menus with shortcuts.
- Dual-pane file manager: copy and move between panes (`F5`/`F6`), drag and drop with Finder, copy and paste, **New Folder**, **Rename**, **Move to Trash**, swap panes, go to folder, hidden-files toggle.
- Copy queue with progress, speed, time left, pause, retry of failed items, and an "If an item exists" setting (ask, skip, replace or keep both). Copies are written under a temporary name and renamed when complete.

**Windows app (C++ and Win32)**
- Same read-only browser as the Linux app, with **Show in Explorer** and **Copy Path**, a path bar you can type in, drives in the sidebar with free space, and light and dark mode.
- One small program with nothing to install. Never asks for administrator rights.
- Sizes are the space files take on disk, as Explorer shows; OneDrive files that are only online count as 0.
- Written to run on Windows 7 SP1 and newer; tested on Windows 11.

**Linux app (GTK 4 and libadwaita)**
- Same read-only browser as the Mac app, with **Show in Files** and **Copy Path**, drives in the sidebar, and a free/total bar for the current filesystem.
- Never asks for administrator rights: folders it cannot read are counted as unreadable.
- Installs for your user, or as a Flatpak.

**Android app (Jetpack Compose)**
- **Overview**: used, free and total storage, and a breakdown into apps, images, videos, audio, other files and system (needs Usage access).
- **Files**: browse shared storage with sizes, rename, new folder, open, copy path, plus a **Dual pane** mode with a copy and move queue that keeps running in the background.
- **Clean up**: large file finder and duplicate finder (size, then SHA-256 of both ends, then of the whole file), with delete after confirmation. It never deletes every copy of a duplicate set.
- **Apps**: each installed app's size, split into app, data and cache.
- **About** tab.

**Web version**
- A local Python server with a browser interface, bound to `127.0.0.1` only, using the standard library; no packages needed. Shares the same remembered sizes as the Mac app.

## Screenshots
**Mac and web app**

![Folder sizes in the Mac and web app](docs/screenshots/mac-web.png)

**Windows**

![Folder sizes in the Windows app](docs/screenshots/windows.png)

**Android**

<img src="docs/screenshots/android-overview.png" alt="Android overview" width="270"> <img src="docs/screenshots/android-files.png" alt="Android folder sizes" width="270">

Shown with a demo folder.

## Project structure

```
diskscout/
├── app.py            # Web version: local Python server (standard library only)
├── web/              # Web version: HTML, CSS and JavaScript
├── macos/            # Native Mac app
│   ├── Sources/      # SwiftUI app, scanner, copy engine and copy queue
│   └── build.sh      # Compiles with swiftc and installs Disk Scout.app
├── linux/            # Native Linux app (Rust, GTK 4, libadwaita)
│   ├── src/          # Scanner, mount handling, cache, window
│   ├── data/         # Desktop file, metainfo, icons
│   ├── flatpak/      # Flatpak manifest and build script
│   └── install.sh    # Builds and installs under ~/.local
├── windows/          # Native Windows app (C++, Win32)
│   ├── src/          # core/ (scanner, cache), ui/ (window)
│   ├── tests/        # Unit tests and a command-line scan
│   └── build.ps1     # Builds and tests both versions
├── winfs.py          # Reads folders for the web version on Windows
├── android/          # Android app (Kotlin, Jetpack Compose)
│   └── app/src/main/java/app/diskscout/  # data/ (scanning, finder), copy/ (copy engine), ui/ (screens)
├── LINUX_PLAN.md     # Design notes for the Linux app
├── WINDOWS_PLAN.md   # Design notes for the Windows app
└── PLATFORM_LOG.md   # Changes tracked across all versions
```

## Tech stack

- **Mac**: Swift (SwiftUI), compiled with `swiftc`; macOS 14 or newer. App version 3.0.
- **Linux**: Rust (edition 2024) with `gtk4` 0.11 (GTK 4.14 API floor), `libadwaita` 0.9 (libadwaita 1.5 floor), `rustix`, `serde_json`. App version 0.1.0.
- **Windows**: C++17 and the plain Win32 API, built with MSVC v143, no libraries. App version 0.1.0.
- **Android**: Kotlin 2.4.21, Jetpack Compose (BOM 2026.09.00) with Material 3, a Java copy engine, Android Gradle Plugin 9.5.1, Gradle 9.9.0; minSdk 26, targetSdk 37. App version 1.2.
- **Web**: Python 3 standard library, plain JavaScript.

## Build & run locally

**Mac** (needs Xcode or the Command Line Tools):

```sh
macos/build.sh
```

This installs **Disk Scout.app** in `~/Applications`; pass a folder to install elsewhere, for example `macos/build.sh /Applications`. The app is signed with your Apple Development certificate if one is installed, otherwise ad hoc.

**Windows** (needs the Visual Studio 2022 C++ build tools):

```powershell
powershell -ExecutionPolicy Bypass -File windows\build.ps1
```

**Linux** (needs Rust and the GTK 4 and libadwaita development packages; these commands come from `linux/README.md` and must be run on Linux):

```sh
sudo dnf install -y cargo rust gtk4-devel libadwaita-devel
```

```sh
linux/install.sh
```

On Ubuntu 24.04 or newer, or Debian 13 or newer, install Rust from rustup, then `sudo apt install build-essential pkg-config libgtk-4-dev libadwaita-1-dev`. Tests and a run from the source tree:

```sh
cd linux && cargo test
```

```sh
cd linux && cargo run
```

Flatpak (needs `flatpak-builder`):

```sh
flatpak install --user flathub org.gnome.Platform//50 org.gnome.Sdk//50 org.freedesktop.Sdk.Extension.rust-stable//25.08
```

```sh
linux/flatpak/build.sh
```

**Android** (needs Android Studio's SDK with the Android 17 / API 37 platform and a full JDK 17 or newer that includes `jlink`):

```sh
cd android && ./gradlew assembleRelease
```

The APK is copied to `android/app/build/outputs/apk/release/Disk Scout 1.2.apk`. `./gradlew assembleDebug` builds `Disk Scout 1.2 debug.apk`, and `./gradlew installRelease` builds and installs over adb. The release key is read from `android/keystore.properties` (properties `storeFile`, `storePassword`, `keyAlias`, `keyPassword`), which is git-ignored together with the keystore and is never in the repo. Without that file, the release build falls back to the debug key. Release and debug builds are signed with different keys, so switching between them needs an uninstall first.

**Web**:

```sh
python3 app.py
```

It opens at <http://127.0.0.1:8765>. Options: `--port 9000`, `--no-browser`, `--background`.

## Deployment notes

- **Android**: sideload the APK (`adb install -r` with the APK from the build step, or copy it to the phone and open it from a file manager).
- **Linux**: `linux/install.sh` installs for your user under `~/.local`; `linux/uninstall.sh` removes it. The Flatpak build also writes `linux/flatpak/diskscout.flatpak`, a single file for other distros. The Flatpak shows Home and drives but not Computer, because `/` inside the sandbox is not the host's.
- **Mac**: the app is built and installed locally; it is not notarised. macOS may ask for access to protected folders (System Settings › Privacy & Security › Full Disk Access).

## About

Disk Scout is a free app by Hardus Bouwer. It has no accounts, and nothing is uploaded.

- **Support my work:** a small gift keeps these apps free. Pay any amount with PayShap (ShapID `0723755590@fnb`), or e-mail for bank details.
- **Get in touch:** [apps@hbit.co.za](mailto:apps@hbit.co.za) · [hbit.co.za](https://hbit.co.za). Questions, ideas or a bug? No sign-up, it goes straight to me.
- **Built with Claude:** designed and directed by Hardus Bouwer; the code was written with Claude Code by Anthropic.
- **More apps:** Free: [Disk Scout](https://github.com/hardbouw/diskscout), [DroidDeck](https://github.com/hardbouw/droiddeck), [Photo Measure](https://github.com/hardbouw/photo-measure), [ImagePrinter](https://github.com/hardbouw/ImagePrinter), [PhotoMark](https://github.com/hardbouw/photomark), [ReaderDeck](https://github.com/hardbouw/readerdeck), [Sonoff Dashboard](https://github.com/hardbouw/sonoff-dashboard), [ScanDeck](https://github.com/hardbouw/scandeck), [CodeDeck](https://github.com/hardbouw/codedeck), [SpeedDeck](https://github.com/hardbouw/speeddeck), [Keyboard Cleaner](https://github.com/hardbouw/keyboard-cleaner), WatchDesk, YoutubeDeck. For businesses: ServiceDeck, Toolify, MailDeck.
- **Need a custom app?** [E-mail me](mailto:apps@hbit.co.za?subject=I%20need%20a%20custom%20app).
- **Changelog:** Android 1.2.1 and Mac 3.0.1 (December 2026) list my other free apps on the About page. Android 1.2: Select all now turns into Select none, so a second press clears the selection. Version 1.1 added the large file finder and the duplicate checker.

## Licence
[MIT](LICENSE). Third-party software it uses or includes keeps its own licences, listed on the app's About page, with texts in [licenses/](licenses/).

## Author

Hardus Bouwer ([hardbouw](https://github.com/hardbouw)).

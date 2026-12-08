# Disk Scout for Android

A small app for finding what's using the storage on your Android phone, and a dual-pane file manager for copying and moving files — the Android sibling of the Disk Scout Mac app in the folder above. It replaces the retired FileCopier Android app. It only changes files when you ask it to (copy, move, rename, new folder, or delete what you pick in **Clean up**) and has no internet permission: links on the About tab open in your browser or messaging app.

It has five tabs:

- **Overview**: used / free / total for the phone's storage (and any SD card). With Usage access, **Calculate what's using it** breaks it down into apps, images, videos, audio, other files and system. Also shows which permissions are on.
- **Files**: browse shared storage (`/storage/emulated/0`, SD cards) with sizes, a size bar per row and the folder's total in the header. Sort by size (default) or name. Tap a file to open it in another app; the **⋮** menu has **Show in Files app**, **Copy path** and **Rename…**. **+ New folder** makes a folder here; **◫ Dual pane** switches to two panes (below).
- **Clean up**: a **large file finder** and a **duplicate file finder**, both with delete (below).
- **Apps**: tap **Calculate app sizes** to see each installed app's size, split into app, data and cache, sortable by total, data, cache, app or name. Tap an app to open its Android App info page.
- **About** (the long sections, My free apps, Changelog and Licences, are folded until tapped, and opening one folds the others): a short note, **I love this app**, a **Donate** badge (a popup with the PayShap ID, tap to copy, and **Request bank details**, which starts an e-mail), sponsors, the free apps and the apps for businesses (small icons; tap one for a popup saying what it is, what it does and where it runs), contact (Hardus Bouwer, apps@hbit.co.za), **Made by AI** (built with Claude), **Changelog** (each version, who made or recommended it, and what it added; the list scrolls inside its card when it gets long, and new versions go at the top of `changelog` in `AboutScreen.kt`), the open-source licences, and a pinned **Need help with a custom app?** line at the bottom.

Nothing is calculated when the app starts; each tab has a button for it. Folder sizes work like the Mac app:

- **Calculate folder sizes** works out the sizes of the folders in the current folder. **Auto-calculate** (off by default) does this automatically whenever you open a folder that hasn't been calculated.
- **Depth** (1–6 levels, default 3) sets how many levels of subfolders one calculation remembers, so opening them afterwards is instant.
- One calculation runs at a time in the background, with progress and a **Stop** button. Symbolic links aren't followed, hard-linked files are counted once, and scans stay on one volume.
- Sizes are remembered on the phone (`files/sizes.json` in the app's private storage, entries older than 30 days are dropped), with "calculated X min ago" and **Recalculate**. Automatic calculations reuse subfolder totals from the last 15 minutes. **Go to… › Forget remembered sizes** clears them.

## Dual pane (copy and move)

Merged from the retired FileCopier app on 2026-12-06. **Files › ◫ Dual pane** shows two folders: side by side on a tablet or in landscape, one above the other on a phone. Tap a pane to make it active (green border). Tap a folder to open it, tap a file or long-press anything to select it; the ⋮ menu has **Select all**.

- **Copy ↓ / Move ↓** sends the active pane's selection to the other pane's folder (the arrow shows the direction). **Swap** swaps the two folders. Each pane has **↑**, a location menu (volumes, Downloads, DCIM…, **Same folder as other pane**, **Type a path…**), **+** for a new folder, and a ⋮ menu with **Rename…**, **Calculate sizes**, **Refresh**, **Show hidden files** and **Sort**.
- **If it exists**: **Ask each time** (default), **Skip**, **Replace** or **Keep both**. Folders with the same name are merged and the choice applies to the files inside.
- **Queue**: every copy or move is a job that runs in turn, with byte progress, speed and time left, and the status of each file (All, Remaining, Done, Issues). **Pause/Resume**, **Cancel**, **Retry** for failed or cancelled files, **Clear finished**. A strip under the panes shows the running job.
- Copies are written under a temporary name and renamed into place only when complete. Moves on one volume are a single rename; across volumes (phone ↔ SD card) the original is removed only after its copy is in place. Free space is checked first. Jobs keep running in the background with a progress notification (a foreground service with a wake lock), so the phone can be locked.
- The panes and remembered folder sizes follow along after a copy, move or rename. **◧ Single pane** goes back to the one-pane view.

## Clean up (large files and duplicates)

Added 2026-12-08. **Large files** lists the biggest files (at least 10 MB, 50 MB, 100 MB, 500 MB or 1 GB; the biggest 500 are shown). **Duplicates** finds files with identical content, whatever their names: files are grouped by size, then by a SHA-256 of their first and last 64 KB, then by a SHA-256 of the whole file. Small files can be skipped (any size, 100 KB, 1 MB, 10 MB).

- **Where to look**: **This folder only**, **Folder + subfolders** or **Whole phone** (every storage volume). **Browse…** opens a folder browser (shortcuts to the folder open in Files, each volume, Download, DCIM, Pictures, Movies, Music, Documents and WhatsApp media; **↑**; tap a folder to open it; **Look here**).
- Tap a file to open it; tick files to select them. In Duplicates the oldest copy of each set is marked, and **Select all copies but the oldest** ticks the rest.
- **Delete** asks first and says how much space it frees. Deleting is permanent: Android has no recycle bin for files apps delete. The app won't delete every copy in a set of duplicates, and skips a file that changed since the search. Remembered folder sizes and the media index are updated afterwards.
- Like the folder sizes: symbolic links aren't followed, searches stay on one volume per root, hard-linked files count once, and `Android/data` and `Android/obb` can't be read.

## About tab

The texts and links are in `AboutConfig` at the top of `ui/AboutScreen.kt`: website, e-mail, WhatsApp number, the PayShap ID, sponsor and custom-app links, the sponsor list (Diamond, Platinum, Gold, Silver, Bronze: icon, name, one line, link) and the two app lists. Empty links fall back to an e-mail to you. The PayShap ID is `PAYSHAP_ID`; the PayShap logo is `res/drawable-nodpi/payshap_logo.png`. The **Licences** card lists every library in the release build (all Apache License 2.0) and shows the licence text from `res/raw/apache_2_0.txt`; update the list in `AboutScreen.kt` when dependencies change. The **Made by AI** card uses a neutral ✳ mark in Claude's colour, not Anthropic's logo. App icons are small PNGs in `res/drawable-nodpi/app_*.png` (or vectors in `res/drawable/app_*.xml`); apps without one show a coloured tile with a symbol. **I love this app** is remembered on the phone only (the app can't send anything).

## Permissions

The app walks you through both on first use; each card has a button that opens the right Settings page.

| Permission | What it's for | Where to turn it on |
| --- | --- | --- |
| **All files access** (`MANAGE_EXTERNAL_STORAGE`) | Reading folder contents and file sizes on shared storage | Settings › Apps › Special app access › All files access › Disk Scout |
| **Notifications** (`POST_NOTIFICATIONS`, Android 13+) | Showing copy progress while the app is in the background; asked the first time something is queued | Settings › Apps › Disk Scout › Notifications |
| **Usage access** (`PACKAGE_USAGE_STATS`) | Per-app sizes through `StorageStatsManager`, and the Overview breakdown | Settings › Apps › Special app access › Usage data access › Disk Scout (Samsung: Settings › Security and privacy › More privacy settings › Usage data access) |

Browsing and sizes only read. Copy, move, rename, new folder and Clean up's delete write to shared storage, so dual pane mode and Clean up need All files access. On Android 8–10 the app asks for the ordinary storage permissions (read and write) instead. The copy queue also uses `FOREGROUND_SERVICE_DATA_SYNC` and `WAKE_LOCK`, which need no setting.

If a switch is greyed out with **Restricted setting** (Android 13+ does this for apps installed from a file rather than adb or a store): open Settings › Apps › Disk Scout, tap **⋮** › **Allow restricted settings**, then try again.

Android hides `Android/data` and `Android/obb` from every app since Android 11, so those folders show as unreadable in **Files**. Their space is counted in each app's data on the **Apps** tab.

## Build

Requirements (all already on this Mac): Android Studio's SDK at `~/Library/Android/sdk` with Android 17 (API 37) platform, and a JDK 17 or newer. The project uses Gradle 9.9 (via the wrapper), Android Gradle Plugin 9.5, Kotlin 2.4 and Jetpack Compose with Material 3; minSdk 26 (Android 8), targetSdk 37.

```bash
cd android
```

```bash
./gradlew assembleRelease
```

The APK lands in `android/app/build/outputs/apk/release/app-release.apk` (about 1.5 MB: minified, not debuggable). The first build downloads Gradle and the libraries, which takes a few minutes. `./gradlew assembleDebug` still builds a debug APK (`apk/debug/app-debug.apk`) for development.

### Release signing key

Release builds are signed with the app's own key, `android/release.jks`, whose passwords are in `android/keystore.properties`. Both are kept out of git. **Back them up**: Android only installs an update over an existing copy when it's signed with the same key. If you lose them, uninstall the app before installing a build signed with a new key. If `keystore.properties` is missing, release builds fall back to the debug key.

A debug build and a release build are signed with different keys, so switching from one to the other also needs an uninstall first (`adb uninstall app.diskscout`), which resets the app's permissions and remembered sizes.

The copy engine (`copy/Engine.java`) is Java, which needs a full JDK with `jlink`. If Gradle can't find Java, or fails with *jlink executable … does not exist*, point it at Android Studio's bundled JDK:

```bash
export JAVA_HOME="/Applications/Android Studio.app/Contents/jbr/Contents/Home"
```

If it can't find the SDK, `local.properties` should contain `sdk.dir=/Users/<you>/Library/Android/sdk` (Android Studio writes this when you open the `android` folder).

You can also open the `android` folder in Android Studio and press Run.

## Install

### With adb (recommended)

1. On the phone, turn on Developer options: Settings › About phone › Software information › tap **Build number** seven times.
2. In Settings › Developer options, turn on **USB debugging** (and/or **Wireless debugging**).
3. Connect the phone by USB and accept the "Allow USB debugging?" prompt, or pair over Wi-Fi:

   ```bash
   adb pair <phone-ip>:<pairing-port>
   ```

   ```bash
   adb connect <phone-ip>:<port>
   ```

4. Check the phone is listed, then install:

   ```bash
   adb devices
   ```

   ```bash
   adb install -r app/build/outputs/apk/release/app-release.apk
   ```

   Or build and install in one step:

   ```bash
   ./gradlew installRelease
   ```

`adb` lives in `~/Library/Android/sdk/platform-tools`; add that folder to your `PATH` if `adb` isn't found.

Installing with adb also avoids the "Restricted setting" block on Usage access.

### Sideloading without a computer connection

1. Copy `app-release.apk` to the phone (USB file transfer, cloud drive, or email to yourself).
2. Open it from the phone's Files / My Files app.
3. Allow your file manager to **Install unknown apps** when asked, then tap **Install**. Play Protect may warn about an unknown developer; choose **Install anyway**.

To uninstall, long-press the Disk Scout icon › **Uninstall**, or `adb uninstall app.diskscout`.

## Code layout

- `data/ScanManager.kt`: the background folder-size calculation (a port of `run_scan` in `app.py`).
- `data/SizeCache.kt`: remembered sizes, the same JSON layout as the Mac app's `sizes.json`.
- `data/FileBrowser.kt`: folder listing with `lstat`, never following links.
- `data/Storage.kt`: volumes, free space, permission checks, and per-app sizes via `StorageStatsManager`.
- `data/Finder.kt`: the large-file and duplicate searches, and delete.
- `data/Opener.kt`: "Open with…", "Show in Files app" and "Copy path".
- `ui/`: the Compose screens and view models; colours come from the Mac app's `style.css`.

# Disk Scout for Android

A small, read-only app for finding what's using the storage on your Android phone — the Android sibling of the Disk Scout Mac app in the folder above. It never deletes, moves or uploads anything, and it has no internet permission.

It has three tabs:

- **Overview**: used / free / total for the phone's storage (and any SD card). With Usage access, **Calculate what's using it** breaks it down into apps, images, videos, audio, other files and system. Also shows which permissions are on.
- **Files**: browse shared storage (`/storage/emulated/0`, SD cards) with sizes, a size bar per row and the folder's total in the header. Sort by size (default) or name. Tap a file to open it in another app; the **⋮** menu has **Show in Files app** and **Copy path**.
- **Apps**: tap **Calculate app sizes** to see each installed app's size, split into app, data and cache, sortable by total, data, cache, app or name. Tap an app to open its Android App info page.

Nothing is calculated when the app starts; each tab has a button for it. Folder sizes work like the Mac app:

- **Calculate folder sizes** works out the sizes of the folders in the current folder. **Auto-calculate** (off by default) does this automatically whenever you open a folder that hasn't been calculated.
- **Depth** (1–6 levels, default 3) sets how many levels of subfolders one calculation remembers, so opening them afterwards is instant.
- One calculation runs at a time in the background, with progress and a **Stop** button. Symbolic links aren't followed, hard-linked files are counted once, and scans stay on one volume.
- Sizes are remembered on the phone (`files/sizes.json` in the app's private storage, entries older than 30 days are dropped), with "calculated X min ago" and **Recalculate**. Automatic calculations reuse subfolder totals from the last 15 minutes. **Go to… › Forget remembered sizes** clears them.

## Permissions

The app walks you through both on first use; each card has a button that opens the right Settings page.

| Permission | What it's for | Where to turn it on |
| --- | --- | --- |
| **All files access** (`MANAGE_EXTERNAL_STORAGE`) | Reading folder contents and file sizes on shared storage | Settings › Apps › Special app access › All files access › Disk Scout |
| **Usage access** (`PACKAGE_USAGE_STATS`) | Per-app sizes through `StorageStatsManager`, and the Overview breakdown | Settings › Apps › Special app access › Usage data access › Disk Scout (Samsung: Settings › Security and privacy › More privacy settings › Usage data access) |

Android asks for "manage" access, but Disk Scout only reads. On Android 8–10 the app asks for the ordinary storage permission instead of All files access.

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

The APK lands in `android/app/build/outputs/apk/release/app-release.apk` (about 1 MB: minified, not debuggable). The first build downloads Gradle and the libraries, which takes a few minutes. `./gradlew assembleDebug` still builds a debug APK (`apk/debug/app-debug.apk`) for development.

### Release signing key

Release builds are signed with the app's own key, `android/release.jks`, whose passwords are in `android/keystore.properties`. Both are kept out of git. **Back them up**: Android only installs an update over an existing copy when it's signed with the same key. If you lose them, uninstall the app before installing a build signed with a new key. If `keystore.properties` is missing, release builds fall back to the debug key.

A debug build and a release build are signed with different keys, so switching from one to the other also needs an uninstall first (`adb uninstall app.diskscout`), which resets the app's permissions and remembered sizes.

If Gradle can't find Java, point it at Android Studio's bundled JDK:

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
- `data/Opener.kt`: "Open with…", "Show in Files app" and "Copy path".
- `ui/`: the Compose screens and view models; colours come from the Mac app's `style.css`.

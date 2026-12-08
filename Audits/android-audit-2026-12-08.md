# Android app audit — 2026-12-08

**Scope:** the whole Android app in `android/` (every Kotlin and Java source, the manifest, resources and Gradle build) as it stood before the 1.1 release, including the new Clean up tab (large files, duplicates, delete) and About tab added the same day. Security, correctness, data safety, threading, and the docs' promises. The Mac, web and Linux versions were not reviewed in this audit.

**Method:** read every source file; `./gradlew lintRelease` (0 errors, 20 warnings, 3 hints); ran the release build on the Pixel 9 emulator (Android 17) with a scratch folder: large-file search, duplicate search, "select all copies but the oldest", delete, the guard against deleting every copy, folder browser, About tab.

**Auditor:** Claude (Claude Code session, Opus 5.5), asked by Hardus ("do a full audit on Disk Scout, fix any issues, then release").

## Findings

| # | Severity | Area | Finding | Status |
| --- | --- | --- | --- | --- |
| A1 | High | `data/SizeCache.kt` | `save()` and `adjustAncestors()` didn't read the cache file first. If nothing had listed a folder yet in this process (for example the app restored straight onto the Clean up tab) a delete would call `adjustAncestors` + `save` on the empty in-memory cache and overwrite `sizes.json`, losing every remembered folder size. | Fixed |
| A2 | Medium | `data/SizeCache.kt` | Saves come from several threads (scanner, copy queue's job-finished handler, rename, Clean up's delete) and all wrote the same `sizes.json.tmp`, so two at once could interleave or rename a half-written file; an older snapshot could also land last. PL-004 had marked this n/a for Android on the assumption that only the scanner saves. | Fixed |
| A3 | Medium | Docs and permission card | `android/README.md` said the app "never deletes anything" and the All files access card listed only copy, move, rename and new folder. Wrong once Clean up can delete. | Fixed |
| A4 | Low | `copy/Engine.java` | A folder copied or moved onto a destination name that is a symbolic link to a folder was "merged into" the link's target (`File.isDirectory` follows links), writing files outside the chosen folder. | Fixed |
| A5 | Low | `copy/TransferService.java` | The copy queue's wake lock had no timeout (lint `WakelockTimeout`). It is released as soon as the queue is idle, but a crash path could hold it. | Fixed |
| A6 | Low | `data/Finder.kt` (new) | "Freed" after a delete counted files that had already disappeared since the search. | Fixed |
| A7 | Low | `ui/CleanScreen.kt` (new) | The "Look in folder" path box started with the cursor at the start, so typing a path appended to the old one. | Fixed (replaced by a folder browser, at Hardus's request) |
| A8 | Low | `res/xml/file_paths.xml` | The FileProvider uses `root-path "."`, which could name any readable file. The provider isn't exported and only grants read access to the one file the user taps in **Open with…**, and SD cards need a root path. | Won't fix: needed for SD cards; no path reaches it except a user-chosen file |
| A9 | Low | Manifest | `allowBackup="false"` without `dataExtractionRules` (lint `DataExtractionRules`). With backup off, Android 12+ also skips the app's files in cloud backup; device-to-device transfer may still copy `sizes.json` and settings, which hold only folder sizes and paths. | Won't fix: nothing sensitive |
| A10 | Info | `ui/AboutScreen.kt` (new) | Contact e-mail, WhatsApp number, donation link, sponsor link and per-app links are empty, so every link goes to `https://hbit.co.za` or a contact fallback that also ends at the website. "I love this app" is stored on the phone only; the developer never sees it (the app has no internet permission). | Open: Hardus to fill in `AboutConfig` |
| A11 | Info | `data/Finder.kt` (new) | A whole-phone duplicate search keeps every file at or above the size floor in memory until it is grouped by size (roughly 150 bytes per file). The default floor is 100 KB, which keeps this small. | Accepted |
| A12 | Info | Gradle | Lint reports newer `lifecycle-*-compose` (2.11.1) and Gradle (9.9.3) patch releases. | Open: update in a quiet build, not in a release |
| A13 | Info | Code style | Lint `UseKtx` (11, `SharedPreferences.edit`), `ModifierParameter` (`StatusLine`), `ObsoleteSdkInt` (`mipmap-anydpi-v26`), `UsableSpace` (free-space check could use `getAllocatableBytes`). | Accepted: no behaviour change |

Checked and fine: release key and `keystore.properties` are git-ignored; no `INTERNET` permission; only the launcher activity is exported; the notification `PendingIntent` is immutable; the copy engine checks copy-into-itself and same-folder cases with canonical paths, writes to a temp file and renames into place, and removes a move's original only after its copy is in place; the scanner and Finder never follow symbolic links and count hard links once; Clean up refuses to delete every copy of a duplicate set, re-checks each file's type and size before deleting, and tells the media index about deletions.

## Fix notes

- **2026-12-08 — Claude (Claude Code, Opus 5.5), same session as the audit.** Fixed A1–A7. A1: `ensureLoaded()` at the start of `adjustAncestors()` and inside `save()`. A2: `save()` runs under a separate write lock and takes its snapshot inside it. A3: README (new Clean up and About sections, "five tabs", delete wording) and the permission card text. A4: `Engine.perform` fails a folder task whose destination is a link ("A link with this name already exists"). A5: 6-hour wake lock timeout. A6: `DeleteResult.freed` counts only files actually deleted. A7: folder browser dialog. Verified with `./gradlew lintRelease` and `assembleRelease`, and on the emulator: large-file search, duplicate search, delete of selected copies (originals kept, copies gone from disk), the every-copy guard, the folder browser. A1/A2 were checked by reading the code (the release build isn't debuggable, so `sizes.json` can't be read on the device). A4 wasn't exercised on a device. Commit: `Android: large file and duplicate finders with delete, About tab, audit fixes`. Still open: A10, A12.

# Disk Scout

## Audits (Hardus, 2026-11-20)
Every audit (security, code, module, process, prompt or verification review) is saved as its own Markdown file in the root `Audits/` folder, named `<topic>-audit-YYYY-MM-DD.md`, in the same commit as any other work of that session (a report-only audit session commits just the audit file). When work fixes any of an audit's findings, append an entry to the **Fix notes** log at the bottom of that audit file in the same commit as the fix: date, agent/session, the findings fixed, what was done, how it was verified, the commit subject, and what is still open. Never delete findings; mark them fixed or won't fix with the reason.

## APK names (Hardus, 2026-12-08)
Always give APKs a user-friendly name: the app name and version number, e.g. `Disk Scout 1.2.apk` (debug builds: `Disk Scout 1.2 debug.apk`), never `app-release.apk`. `android/app/build.gradle.kts` does this automatically after `assembleRelease`/`assembleDebug`, copying the APK to that name in `app/build/outputs/apk/<type>/`; send or share that file. Bump `versionCode` and `versionName` (and add a Changelog entry at the top of `changelog` in `about-page.json`) for each new release.

## About page (Hardus, 2026-12-10)
Every version's About page is the shared one from AboutKit (`../AboutKit`, its own repo); don't build a per-app About screen. Disk Scout's own part (name, support line, changelog, licences for every platform) is `about-page.json` at the repo root; non-Apache licence texts it links are in `licenses/`. Its entry in the other apps' lists is `about-app.json` + `about-icon.png` here.
- Android includes AboutKit as the `:about` Gradle module (`android/settings.gradle.kts`) and reads `about-page.json` at build time (`za.co.hbit.about.AppPage.about`, shown on the About tab in `MainActivity.kt`).
- Mac (`macos/Sources/About/`, "About Disk Scout" in the app menu), Linux (`linux/aboutkit/`, the menu's "About Disk Scout") and web (`web/aboutkit/`, the About button at the top) use copies made by `python3 -I "../AboutKit/tools/aboutkit.py" sync` (run from the repo root). Don't edit those copies. Run sync after any change to `about-page.json` and before every release of the Mac, Linux or web version, and commit the result.

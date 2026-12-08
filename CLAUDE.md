# Disk Scout

## Audits (Hardus, 2026-11-20)
Every audit (security, code, module, process, prompt or verification review) is saved as its own Markdown file in the root `Audits/` folder, named `<topic>-audit-YYYY-MM-DD.md`, in the same commit as any other work of that session (a report-only audit session commits just the audit file). When work fixes any of an audit's findings, append an entry to the **Fix notes** log at the bottom of that audit file in the same commit as the fix: date, agent/session, the findings fixed, what was done, how it was verified, the commit subject, and what is still open. Never delete findings; mark them fixed or won't fix with the reason.

## APK names (Hardus, 2026-12-08)
Always give APKs a user-friendly name: the app name and version number, e.g. `Disk Scout 1.2.apk` (debug builds: `Disk Scout 1.2 debug.apk`), never `app-release.apk`. `android/app/build.gradle.kts` does this automatically after `assembleRelease`/`assembleDebug`, copying the APK to that name in `app/build/outputs/apk/<type>/`; send or share that file. Bump `versionCode` and `versionName` (and add a Changelog entry in `AboutScreen.kt`) for each new release.

# Disk Scout for Windows

A desktop window around the web version (`../../app.py` and `../../web/`), so Disk Scout runs on Windows as an app with its own Start menu entry, taskbar icon and window, instead of a browser tab. It's the first Windows version. A native app will replace it later, with the same scanning rules (see "Carrying over to the native app" below).

## Requirements

- Windows 10 or 11 with the **Microsoft Edge WebView2 Runtime** (part of Windows 11; on Windows 10 it comes with Edge updates).
- **Python 3.9 or newer**, found as `py -3` or `python` (set `DISKSCOUT_PYTHON` to a `python.exe` to choose one). The server uses only the standard library.
- To build: the **.NET 10 SDK** or newer. To run: the .NET 10 Desktop Runtime, which the SDK includes.

No administrator rights are needed to build, install or run it.

## Build and install

```powershell
powershell -ExecutionPolicy Bypass -File windows\webview2\build.ps1
```

This publishes the app, copies `app.py`, `winfs.py` and `web\` into a `server` folder next to it, installs everything in `%LOCALAPPDATA%\Programs\Disk Scout` and adds **Disk Scout** to the Start menu. Run it again after changing the C# sources, `app.py`, `winfs.py` or `web\`. A running copy is closed first.

- `-NoInstall` only builds, into `windows\webview2\build\Disk Scout`.
- `-Destination <folder>` installs somewhere else. The script only replaces a folder that holds an earlier install or is empty.

To remove it: `powershell -ExecutionPolicy Bypass -File windows\webview2\uninstall.ps1`. Add `-RemoveData` to also delete the remembered sizes and settings.

During development, `dotnet run --project windows/webview2` runs the app straight from the repository: it finds `app.py` by looking upwards from the build folder.

## How it works

| Piece | What it does |
| --- | --- |
| `Program.cs` | One window at a time: opening Disk Scout again brings the open window to the front. |
| `ServerHost.cs` | Finds Python and the server files, then starts `app.py --port 8765 --no-browser --background --exit-with <app's PID>`. If Disk Scout is already answering on 8765 (for example `py app.py` started by hand), the window uses that server instead. If another program has the port, it tries 8766 to 8774. |
| `MainForm.cs` | The WebView2 window: dark title bar, the page's title as the window title, window size and position remembered, and a page explaining what's wrong if the server can't start (Python missing, files missing, or the server's last log lines). Links that leave the app open in the default browser. |
| `../../winfs.py` | Windows support for `app.py`: reads each folder in one pass with `GetFileInformationByHandleEx(FileIdBothDirectoryInfo)`, lists drives, and opens Explorer for **Show in Explorer**. |

The server stops when the window closes (`--exit-with`), after cancelling any calculation and saving the remembered sizes. `Alt+↑` goes up one folder, and WebView2's own keys work as in Edge (`Alt+←` / `Alt+→` back and forward, `F5` reload, `Ctrl` + mouse wheel to zoom).

### Files it keeps

All in `%LOCALAPPDATA%\DiskScout`:

| File | |
| --- | --- |
| `sizes.json` | Remembered folder sizes, in the same format as the Mac and Linux apps (30-day expiry). `py app.py` on Windows uses the same file. |
| `window.json` | Window size, position and maximized state. |
| `server.log` | The server's output from the latest launch. |
| `WebView2\` | The WebView2 profile, which holds the page's own settings (Auto-calculate, Depth and sort order). |

## Windows sizes and boundaries

`os.scandir` on Windows doesn't report file IDs or link counts, and asking for them with `os.lstat` opens every file: about 0.3 ms each, which would add minutes to a scan of `C:\`. `winfs.list_entries` gets the allocated size, attributes, reparse tag and file ID for a whole folder in one call, and reads `C:\Program Files` (136,000 files) in about 5 s on the development machine.

- **Sizes** are allocated bytes (Explorer's **Size on disk**), like `st_blocks` on the Mac and Linux. OneDrive files that are only in the cloud take 0 bytes.
- **Hard links** are counted once, by file ID, on NTFS and ReFS. Other filesystems (FAT, exFAT, most network shares) don't have stable file IDs, so files there are all counted; those filesystems don't have hard links anyway. `C:\Windows` here has 66,000 extra links into `WinSxS`.
- **Links aren't followed**: symbolic links, junctions and volume mount points (reparse points whose tag is a *name surrogate*) show with ↗ and count as 0, as NTFS keeps their target in the file record. Cloud-file reparse points (OneDrive) aren't name surrogates, so those folders are walked normally.
- **One drive per scan** follows from that, because another drive mounted in a folder is a mount point. There's no device comparison as on the Mac.
- **Unreadable folders**, such as `C:\System Volume Information` and other users' profiles, are counted in the status line ("… items Windows couldn't read"). There's no elevation. On the development machine a scan of all of `C:` checks 1.4 million items in about 100 s and can't read 564 folders, so it counts 170 GB of the 202 GB that Windows reports as used. The rest is mostly restore points and NTFS's own metadata.
- **Long paths** work: folders are opened with the `\\?\` prefix.

## Carrying over to the native app

The web wrapper is meant to be replaced. When the native Windows app is built, keep:

- the cache file and format (`%LOCALAPPDATA%\DiskScout\sizes.json`, `{"version":1,"entries":{parent:{name:[bytes,at]}}}`), so remembered sizes survive the switch;
- the scanning rules above (`FileIdBothDirectoryInfo` or `NtQueryDirectoryFile`, file-ID hard-link detection on NTFS/ReFS, name-surrogate reparse points not followed);
- Home plus drives as the locations, and **Show in Explorer**.

Add a column for it in [PLATFORM_LOG.md](../../PLATFORM_LOG.md) (or reuse **Windows**) and retire this folder once it ships.

"""Compare the native scanner with the web version's (app.py) on real folders.

For each folder, runs windows/build/<arch>/scan_check.exe and app.py's run_scan with
separate temporary caches, then compares the totals of the folder and of each subfolder.
It also checks that each app reads the other's cache file the same way.

    py windows\\tools\\compare_with_web.py [folder ...] [--arch x64|x86|both] [--tolerance 0.1]

Without folders it compares %USERPROFILE%, C:\\Program Files and C:\\Windows. Files that
change between the two runs (browser caches, logs) explain small differences, so the
tolerance is a percentage (default 0.1%) per folder.
"""

from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO))
import app  # noqa: E402  (the web version)


def native_scan(exe: Path, folder: str, cache: Path) -> dict:
    output = subprocess.run([str(exe), folder, "--depth", "1", "--json", "--cache", str(cache)],
                            capture_output=True, check=False)
    if not output.stdout:
        raise RuntimeError(f"scan_check printed nothing: {output.stderr!r}")
    return json.loads(output.stdout.decode("utf-8"))


def web_scan(folder: str, cache: Path) -> dict:
    app.CACHE = app.SizeCache(cache)
    job = app.ScanJob(folder, 1, True)
    started = time.perf_counter()
    app.run_scan(job)
    seconds = time.perf_counter() - started
    total = app.CACHE.get(folder)
    return {
        "status": job.status,
        "total": total[0] if total else -1,
        "scanned": job.scanned,
        "errors": job.errors,
        "seconds": seconds,
        "children": {name: value[0] for name, value in app.CACHE.children(folder).items()},
    }


def percent(a: int, b: int) -> float:
    if a == b:
        return 0.0
    return abs(a - b) * 100.0 / max(abs(a), abs(b), 1)


def gb(value: int) -> str:
    return f"{value / 1e9:.3f} GB"


def cache_interop(exe: Path, native_file: Path, web_file: Path) -> list[str]:
    """Each app loads the other's file; the entries must match what the writer had."""
    problems = []
    web_reads_native = app.SizeCache(native_file)
    web_reads_native.load()
    native_view = json.loads(subprocess.run([str(exe), "--read-cache", str(native_file)], capture_output=True,
                                            check=True).stdout.decode("utf-8"))["entries"]
    if web_reads_native.data != {p: {n: list(v) for n, v in c.items()} for p, c in native_view.items()}:
        problems.append("app.py reads the native cache file differently from the native app")
    native_reads_web = json.loads(subprocess.run([str(exe), "--read-cache", str(web_file)], capture_output=True,
                                                 check=True).stdout.decode("utf-8"))["entries"]
    web_view = app.SizeCache(web_file)
    web_view.load()
    if {p: {n: list(v) for n, v in c.items()} for p, c in native_reads_web.items()} != web_view.data:
        problems.append("the native app reads app.py's cache file differently from app.py")
    return problems


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("folders", nargs="*")
    parser.add_argument("--arch", default="x64", choices=["x64", "x86", "both"])
    parser.add_argument("--tolerance", type=float, default=0.1)
    args = parser.parse_args()
    folders = args.folders or [str(Path.home()), r"C:\Program Files", r"C:\Windows"]
    archs = ["x64", "x86"] if args.arch == "both" else [args.arch]
    failed = False

    with tempfile.TemporaryDirectory(prefix="diskscout-compare-") as temp:
        temp_path = Path(temp)
        for index, folder in enumerate(folders):
            folder = app.validate_directory(folder)
            web_file = temp_path / f"web-{index}.json"
            web = web_scan(folder, web_file)
            for arch in archs:
                exe = REPO / "windows" / "build" / arch / "scan_check.exe"
                native_file = temp_path / f"native-{arch}-{index}.json"
                native = native_scan(exe, folder, native_file)
                difference = percent(native["total"], web["total"])
                ok = native["status"] == "done" and difference <= args.tolerance
                print(f"{folder} [{arch}]: native {gb(native['total'])} in {native['seconds']:.1f} s "
                      f"({native['scanned']:,} items, {native['errors']} unreadable); "
                      f"web {gb(web['total'])} in {web['seconds']:.1f} s "
                      f"({web['scanned']:,} items, {web['errors']} unreadable); "
                      f"difference {difference:.4f}% {'OK' if ok else 'TOO LARGE'}")
                for name in sorted(set(native["children"]) | set(web["children"])):
                    a = native["children"].get(name, -1)
                    b = web["children"].get(name, -1)
                    if percent(a, b) > args.tolerance and abs(a - b) > 1_000_000:
                        print(f"    {name}: native {gb(a)}, web {gb(b)}")
                problems = cache_interop(exe, native_file, web_file)
                for problem in problems:
                    print(f"    cache: {problem}")
                failed = failed or not ok or bool(problems)
    print("Comparison failed" if failed else "Comparison passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

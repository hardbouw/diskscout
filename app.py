#!/usr/bin/env python3
"""A read-only, localhost web app for exploring disk usage."""

from __future__ import annotations

import argparse
import json
import os
import secrets
import shutil
import stat
import subprocess
import sys
import threading
import time
import urllib.request
import webbrowser
from concurrent.futures import ThreadPoolExecutor
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlparse

WINDOWS = sys.platform == "win32"
if WINDOWS:
    import winfs


APP_ID = "diskscout"
APP_VERSION = "2.0"  # also WEB_VERSION in web/app.js (shown on the About page)
HOST = "127.0.0.1"
DEFAULT_PORT = 8765
WEB_DIR = Path(__file__).resolve().parent / "web"
if WINDOWS:
    CACHE_FILE = Path(os.environ.get("LOCALAPPDATA") or Path.home() / "AppData" / "Local") / "DiskScout" / "sizes.json"
else:
    CACHE_FILE = Path.home() / "Library" / "Caches" / "DiskScout" / "sizes.json"
CACHE_MAX_AGE = 30 * 24 * 3600  # forget sizes older than 30 days
REUSE_SECONDS = 15 * 60  # automatic scans reuse subfolder totals newer than this
DEFAULT_DEPTH = 3
MAX_DEPTH = 6
IDLE_TIMEOUT = 20 * 60  # background mode exits after this long without requests
# On macOS the Data volume is firmlinked into /Users, /Applications, /Library, ...
# Walking it as well as those folders would count the same bytes twice.
FIRMLINKED_DATA_VOLUME = "/System/Volumes/Data"

SCANNER = ThreadPoolExecutor(max_workers=1)
STATE_LOCK = threading.Lock()
LAST_REQUEST = time.monotonic()


def disk_bytes(file_stat: os.stat_result) -> int:
    """Return allocated bytes where the filesystem provides that information."""
    blocks = getattr(file_stat, "st_blocks", None)
    return max(0, blocks * 512) if blocks is not None else max(0, file_stat.st_size)


def is_root(path: str) -> bool:
    """True for "/" and for Windows drive roots such as "C:\\"."""
    return os.path.dirname(path) == path


def split_path(path: str) -> tuple[str, str]:
    if is_root(path):
        return "", path
    return os.path.dirname(path), os.path.basename(path)


def parent_of(path: str) -> str | None:
    return None if is_root(path) else os.path.dirname(path)


def relative_depth(path: str, base: str) -> int | None:
    """How many levels `path` sits below `base`, or None if it is outside it."""
    if path == base:
        return 0
    prefix = base if base.endswith(os.sep) else base + os.sep
    if not path.startswith(prefix):
        return None
    return len(path[len(prefix):].split(os.sep))


def crumbs(path: str) -> list[dict]:
    """The folders from the root down to `path`, for the path bar."""
    chain = [path]
    while not is_root(chain[-1]):
        chain.append(os.path.dirname(chain[-1]))
    chain.reverse()
    root = chain[0]
    root_name = "Computer" if root == "/" else root.rstrip("\\/") or root
    return [{"name": root_name, "path": root}] + [
        {"name": os.path.basename(item), "path": item} for item in chain[1:]
    ]


class SizeCache:
    """Remembers calculated folder totals, keyed by parent folder then name."""

    def __init__(self, file: Path) -> None:
        self.file = file
        self.lock = threading.Lock()
        self.data: dict[str, dict[str, list]] = {}

    def get(self, path: str) -> tuple[int, float] | None:
        parent, name = split_path(path)
        with self.lock:
            value = self.data.get(parent, {}).get(name)
        return (value[0], value[1]) if value else None

    def children(self, parent: str) -> dict[str, tuple[int, float]]:
        with self.lock:
            return {name: (v[0], v[1]) for name, v in self.data.get(parent, {}).items()}

    def put(self, path: str, size: int, when: float) -> None:
        parent, name = split_path(path)
        with self.lock:
            self.data.setdefault(parent, {})[name] = [size, when]

    def adjust_ancestors(self, path: str, delta: int) -> None:
        """Keep remembered parent totals roughly right after a subfolder is rescanned."""
        if delta == 0:
            return
        current = path
        with self.lock:
            while not is_root(current):
                current = os.path.dirname(current)
                parent, name = split_path(current)
                value = self.data.get(parent, {}).get(name)
                if value:
                    value[0] = max(0, value[0] + delta)

    def load(self) -> None:
        try:
            raw = json.loads(self.file.read_text(encoding="utf-8"))
            entries = raw.get("entries", {}) if raw.get("version") == 1 else {}
        except (OSError, ValueError, AttributeError):
            return
        cutoff = time.time() - CACHE_MAX_AGE
        clean: dict[str, dict[str, list]] = {}
        for parent, children in entries.items():
            if not isinstance(children, dict):
                continue
            kept = {
                name: [int(v[0]), float(v[1])]
                for name, v in children.items()
                if isinstance(v, list) and len(v) == 2 and v[1] >= cutoff
            }
            if kept:
                clean[parent] = kept
        with self.lock:
            self.data = clean

    def save(self) -> None:
        with self.lock:
            payload = json.dumps({"version": 1, "entries": self.data}, separators=(",", ":"))
        try:
            self.file.parent.mkdir(parents=True, exist_ok=True)
            temporary = self.file.with_suffix(".tmp")
            temporary.write_text(payload, encoding="utf-8")
            os.replace(temporary, self.file)
        except OSError as error:
            print(f"Could not save size cache: {error}", file=sys.stderr)


CACHE = SizeCache(CACHE_FILE)


class ScanJob:
    def __init__(self, path: str, depth: int, force: bool) -> None:
        self.id = secrets.token_urlsafe(12)
        self.path = path
        self.depth = depth
        self.force = force
        self.status = "queued"  # queued, scanning, done, cancelled, error
        self.scanned = 0
        self.errors = 0
        self.current: str | None = None
        self.error: str | None = None
        self.started = time.time()
        self.finished: float | None = None
        self.cancel_event = threading.Event()
        # On Windows, hard links are recognised by file ID, which only NTFS and ReFS make unique.
        self.unique_ids = WINDOWS and winfs.has_unique_file_ids(path)

    @property
    def active(self) -> bool:
        return self.status in ("queued", "scanning")

    def covers(self, path: str) -> bool:
        """True when this scan will produce sizes for the subfolders of `path`."""
        depth = relative_depth(path, self.path)
        return depth is not None and depth + 1 <= self.depth

    def to_dict(self) -> dict:
        return {
            "id": self.id,
            "path": self.path,
            "depth": self.depth,
            "status": self.status,
            "scanned": self.scanned,
            "errors": self.errors,
            "current": self.current,
            "error": self.error,
            "started": self.started,
            "finished": self.finished,
        }


CURRENT_JOB: ScanJob | None = None


def read_directory(job: ScanJob, path: str, frame_dev: int | None, seen: set) -> tuple[int, list]:
    """Sum the files directly inside `path` and list the subfolders to walk next.

    Each subfolder is (path, the folder's own bytes, its device).
    """
    total = 0
    subfolders = []
    try:
        with os.scandir(path) as iterator:
            for item in iterator:
                job.scanned += 1
                try:
                    info = item.stat(follow_symlinks=False)
                except OSError:
                    job.errors += 1
                    continue
                mode = info.st_mode
                if stat.S_ISLNK(mode):
                    continue
                if stat.S_ISDIR(mode):
                    # Don't wander onto other volumes mounted inside this one.
                    if frame_dev is not None and info.st_dev != frame_dev:
                        continue
                    if frame_dev is not None and item.path == FIRMLINKED_DATA_VOLUME:
                        continue
                    subfolders.append((item.path, disk_bytes(info), info.st_dev))
                    continue
                if info.st_nlink > 1:
                    key = (info.st_dev, info.st_ino)
                    if key in seen:
                        continue
                    seen.add(key)
                total += disk_bytes(info)
    except OSError:
        job.errors += 1
    return total, subfolders


def read_directory_windows(job: ScanJob, path: str, frame_dev: int | None, seen: set) -> tuple[int, list]:
    """The Windows version of read_directory, reading each folder in one pass with file IDs.

    Links, junctions and mount points are never followed, so a scan stays on one volume
    without comparing devices. Folders count no bytes of their own.
    """
    total = 0
    subfolders = []
    try:
        entries = winfs.list_entries(path)
    except OSError:
        job.errors += 1
        return total, subfolders
    prefix = path if path.endswith(os.sep) else path + os.sep
    for name, attributes, allocated, _modified, file_id, tag in entries:
        job.scanned += 1
        if winfs.is_link(attributes, tag):
            continue
        if attributes & winfs.FILE_ATTRIBUTE_DIRECTORY:
            subfolders.append((prefix + name, 0, None))
            continue
        if job.unique_ids:
            # Hard links share a file ID; count the file the first time it's met.
            if file_id in seen:
                continue
            seen.add(file_id)
        total += allocated
    return total, subfolders


if WINDOWS:
    read_directory = read_directory_windows  # noqa: F811


def run_scan(job: ScanJob) -> None:
    """Walk the folder tree depth-first, remembering each folder's total as it completes."""
    if job.cancel_event.is_set():
        job.status = "cancelled"
        job.finished = time.time()
        return
    job.status = "scanning"
    seen: set = set()
    try:
        root_info = os.lstat(job.path)
    except OSError as error:
        job.status = "error"
        job.error = error.strerror or str(error)
        job.finished = time.time()
        return

    root_total, root_children = read_directory(job, job.path, None, seen)
    root_bytes = 0 if WINDOWS else disk_bytes(root_info)
    # Each frame: [path, depth, device, running total, subfolders still to walk]
    stack = [[job.path, 0, None, root_bytes + root_total, root_children]]
    previous_root = CACHE.get(job.path)
    try:
        while stack:
            if job.cancel_event.is_set():
                job.status = "cancelled"
                break
            frame = stack[-1]
            if frame[4]:
                child_path, child_bytes, child_dev = frame[4].pop()
                child_depth = frame[1] + 1
                if child_depth == 1:
                    job.current = child_path
                if not job.force:
                    remembered = CACHE.get(child_path)
                    if remembered and time.time() - remembered[1] < REUSE_SECONDS:
                        frame[3] += remembered[0]
                        continue
                total, children = read_directory(job, child_path, child_dev, seen)
                stack.append([child_path, child_depth, child_dev, child_bytes + total, children])
                continue
            stack.pop()
            if frame[1] <= job.depth:
                CACHE.put(frame[0], frame[3], time.time())
            if stack:
                stack[-1][3] += frame[3]
            else:
                if previous_root:
                    CACHE.adjust_ancestors(job.path, frame[3] - previous_root[0])
        if job.status == "scanning":
            job.status = "done"
    except Exception as error:  # keep the server alive whatever happens in a scan
        job.status = "error"
        job.error = str(error)
    finally:
        job.current = None
        job.finished = time.time()
        CACHE.save()


def start_scan(path: str, depth: int, force: bool) -> ScanJob:
    global CURRENT_JOB
    with STATE_LOCK:
        existing = CURRENT_JOB
        if existing and existing.active and not force and existing.covers(path):
            return existing
        if existing and existing.active:
            existing.cancel_event.set()
        job = ScanJob(path, depth, force)
        CURRENT_JOB = job
    SCANNER.submit(run_scan, job)
    return job


def validate_directory(raw_path: str) -> str:
    if not os.path.isabs(raw_path):
        raise ValueError("The requested path must be absolute.")
    path = os.path.abspath(os.path.normpath(raw_path))
    if WINDOWS and path[1:2] == ":":
        path = path[0].upper() + path[1:]  # one spelling per drive, so remembered sizes match
    try:
        info = os.lstat(path)
    except OSError as error:
        raise OSError(error.errno, error.strerror, path) from error
    if stat.S_ISLNK(info.st_mode):
        raise ValueError("Symbolic links are not followed.")
    if WINDOWS and winfs.stat_is_link(info):
        raise ValueError("Links and junctions are not followed.")
    if not stat.S_ISDIR(info.st_mode):
        raise NotADirectoryError(path)
    return path


def list_directory_windows(path: str) -> list[dict]:
    remembered = CACHE.children(path)
    prefix = path if path.endswith(os.sep) else path + os.sep
    entries = []
    for name, attributes, allocated, modified, _file_id, tag in winfs.list_entries(path):
        kind = winfs.entry_kind(attributes, tag)
        row = {
            "name": name,
            "path": prefix + name,
            "kind": kind,
            "bytes": allocated,
            "sizedAt": None,
            "modified": modified,
            "error": None,
        }
        if kind == "folder":
            known = remembered.get(name)
            row["bytes"], row["sizedAt"] = known if known else (None, None)
        entries.append(row)
    return entries


def list_directory(path: str) -> list[dict]:
    if WINDOWS:
        return list_directory_windows(path)
    remembered = CACHE.children(path)
    entries = []
    with os.scandir(path) as iterator:
        for item in iterator:
            row = {
                "name": item.name,
                "path": item.path,
                "kind": "unknown",
                "bytes": None,
                "sizedAt": None,
                "modified": None,
                "error": None,
            }
            try:
                info = item.stat(follow_symlinks=False)
                row["bytes"] = disk_bytes(info)
                row["modified"] = info.st_mtime
                if stat.S_ISLNK(info.st_mode):
                    row["kind"] = "link"
                elif stat.S_ISDIR(info.st_mode):
                    row["kind"] = "folder"
                    known = remembered.get(item.name)
                    row["bytes"], row["sizedAt"] = known if known else (None, None)
                elif stat.S_ISREG(info.st_mode):
                    row["kind"] = "file"
                else:
                    row["kind"] = "other"
            except OSError as error:
                row["error"] = error.strerror or str(error)
            entries.append(row)
    return entries


def volume_usage(path: str) -> dict | None:
    # statvfs's f_blocks and f_bavail on the Mac; GetDiskFreeSpaceEx on Windows.
    try:
        usage = shutil.disk_usage(path)
    except OSError:
        return None
    if usage.total <= 0:
        return None
    return {"total": usage.total, "free": usage.free}


def location_roots() -> list[dict]:
    home = str(Path.home())
    roots = [{"name": "Home", "path": home}]
    if WINDOWS:
        return roots + winfs.drives()
    roots.append({"name": "Computer", "path": "/"})
    if os.path.isdir("/Volumes"):
        roots.append({"name": "Volumes", "path": "/Volumes"})
    return roots


def reveal(path: str) -> None:
    if WINDOWS:
        winfs.reveal(path)
    else:
        subprocess.run(["/usr/bin/open", "-R", path], check=False, timeout=10)


def folder_sizes(path: str) -> dict:
    return {name: {"bytes": v[0], "sizedAt": v[1]} for name, v in CACHE.children(path).items()}


def job_summary(path: str) -> dict | None:
    with STATE_LOCK:
        job = CURRENT_JOB
    if job is None:
        return None
    summary = job.to_dict()
    summary["covers"] = job.covers(path)
    return summary


class DiskScoutHandler(BaseHTTPRequestHandler):
    server_version = f"DiskScout/{APP_VERSION}"

    def allowed_origins(self) -> set[str]:
        port = self.server.server_address[1]
        return {f"127.0.0.1:{port}", f"localhost:{port}"}

    def valid_request(self) -> bool:
        global LAST_REQUEST
        LAST_REQUEST = time.monotonic()
        if self.headers.get("Host", "").lower() not in self.allowed_origins():
            self.send_json(HTTPStatus.FORBIDDEN, {"error": "Requests must use the local app address."})
            return False
        return True

    def valid_post(self) -> bool:
        """Reject requests that other websites could send to this local server."""
        origin = self.headers.get("Origin")
        if origin is not None and urlparse(origin).netloc.lower() not in self.allowed_origins():
            self.send_json(HTTPStatus.FORBIDDEN, {"error": "Cross-site requests are not allowed."})
            return False
        if not self.headers.get("Content-Type", "").startswith("application/json"):
            self.send_json(HTTPStatus.UNSUPPORTED_MEDIA_TYPE, {"error": "Expected JSON."})
            return False
        return True

    def send_json(self, status: HTTPStatus, body: dict) -> None:
        payload = json.dumps(body).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(payload)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(payload)

    def read_json(self) -> dict:
        length = int(self.headers.get("Content-Length", "0"))
        if length > 8192:
            raise ValueError("Request body is too large.")
        body = json.loads(self.rfile.read(length) or b"{}")
        if not isinstance(body, dict):
            raise ValueError("Request body must be a JSON object.")
        return body

    def do_GET(self) -> None:
        if not self.valid_request():
            return
        request = urlparse(self.path)
        query = parse_qs(request.query)
        try:
            if request.path == "/api/ping":
                self.send_json(HTTPStatus.OK, {"app": APP_ID, "pid": os.getpid()})
                return

            if request.path == "/api/roots":
                self.send_json(HTTPStatus.OK, {
                    "roots": location_roots(),
                    "defaultDepth": DEFAULT_DEPTH,
                    "maxDepth": MAX_DEPTH,
                    "background": getattr(self.server, "background", False),
                    "system": "Windows" if WINDOWS else "macOS",
                    "fileManager": "Explorer" if WINDOWS else "Finder",
                })
                return

            if request.path == "/api/browse":
                path = validate_directory(query.get("path", [str(Path.home())])[0])
                total = CACHE.get(path)
                self.send_json(HTTPStatus.OK, {
                    "path": path,
                    "parent": parent_of(path),
                    "crumbs": crumbs(path),
                    "entries": list_directory(path),
                    "total": {"bytes": total[0], "sizedAt": total[1]} if total else None,
                    "volume": volume_usage(path),
                    "job": job_summary(path),
                })
                return

            if request.path == "/api/status":
                path = os.path.abspath(query.get("path", ["/"])[0])
                total = CACHE.get(path)
                self.send_json(HTTPStatus.OK, {
                    "job": job_summary(path),
                    "sizes": folder_sizes(path),
                    "total": {"bytes": total[0], "sizedAt": total[1]} if total else None,
                })
                return

            if request.path == "/":
                self.serve_file("index.html", "text/html; charset=utf-8")
                return
            if request.path in ("/app.js", "/style.css", "/favicon.svg"):
                name = request.path.lstrip("/")
                types = {
                    "js": "text/javascript; charset=utf-8",
                    "css": "text/css; charset=utf-8",
                    "svg": "image/svg+xml",
                }
                self.serve_file(name, types[name.rsplit(".", 1)[1]])
                return
            if request.path.startswith("/aboutkit/"):
                self.serve_aboutkit(request.path)
                return
            self.send_json(HTTPStatus.NOT_FOUND, {"error": "Not found."})
        except (OSError, ValueError) as error:
            status = HTTPStatus.FORBIDDEN if isinstance(error, PermissionError) else HTTPStatus.BAD_REQUEST
            self.send_json(status, {"error": str(error)})

    def do_POST(self) -> None:
        if not self.valid_request() or not self.valid_post():
            return
        route = urlparse(self.path).path
        try:
            body = self.read_json()
            if route == "/api/scan":
                path = validate_directory(str(body.get("path", "")))
                depth = int(body.get("depth", DEFAULT_DEPTH))
                depth = max(1, min(MAX_DEPTH, depth))
                job = start_scan(path, depth, bool(body.get("force", False)))
                summary = job.to_dict()
                summary["covers"] = job.covers(path)
                self.send_json(HTTPStatus.ACCEPTED, {"job": summary})
                return

            if route == "/api/scan/cancel":
                with STATE_LOCK:
                    job = CURRENT_JOB
                if job and job.active and job.id == body.get("id"):
                    job.cancel_event.set()
                self.send_json(HTTPStatus.OK, {"ok": True})
                return

            if route == "/api/reveal":
                raw = str(body.get("path", ""))
                if not os.path.isabs(raw) or not os.path.lexists(raw):
                    raise ValueError("That item no longer exists.")
                reveal(os.path.normpath(raw))
                self.send_json(HTTPStatus.OK, {"ok": True})
                return

            self.send_json(HTTPStatus.NOT_FOUND, {"error": "Not found."})
        except (OSError, ValueError, TypeError, json.JSONDecodeError, subprocess.SubprocessError) as error:
            status = HTTPStatus.FORBIDDEN if isinstance(error, PermissionError) else HTTPStatus.BAD_REQUEST
            self.send_json(status, {"error": str(error)})

    def serve_aboutkit(self, route: str) -> None:
        """The shared About page (web/aboutkit/, synced from AboutKit): its script and data bundle."""
        types = {
            "js": "text/javascript; charset=utf-8",
            "json": "application/json; charset=utf-8",
            "png": "image/png",
            "txt": "text/plain; charset=utf-8",
        }
        base = (WEB_DIR / "aboutkit").resolve()
        path = (WEB_DIR / route.lstrip("/")).resolve()
        content_type = types.get(path.suffix.lstrip("."))
        if content_type is None or not path.is_relative_to(base) or not path.is_file():
            self.send_json(HTTPStatus.NOT_FOUND, {"error": "Not found."})
            return
        content = path.read_bytes()
        self.send_response(HTTPStatus.OK)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(content)))
        self.send_header("Cache-Control", "no-cache")
        self.end_headers()
        self.wfile.write(content)

    def serve_file(self, name: str, content_type: str) -> None:
        path = (WEB_DIR / name).resolve()
        if path.parent != WEB_DIR:
            self.send_json(HTTPStatus.NOT_FOUND, {"error": "Not found."})
            return
        try:
            content = path.read_bytes()
        except OSError as error:
            self.send_json(HTTPStatus.NOT_FOUND, {"error": str(error)})
            return
        self.send_response(HTTPStatus.OK)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(content)))
        self.send_header("Cache-Control", "no-cache")
        self.end_headers()
        self.wfile.write(content)

    def log_message(self, format: str, *args: object) -> None:
        if not getattr(self.server, "background", False):
            print("%s - %s" % (self.address_string(), format % args))


def already_running(url: str) -> bool:
    try:
        with urllib.request.urlopen(f"{url}/api/ping", timeout=1) as response:
            return json.load(response).get("app") == APP_ID
    except (OSError, ValueError):
        return False


def watch_for_idle(server: ThreadingHTTPServer) -> None:
    while True:
        time.sleep(30)
        with STATE_LOCK:
            busy = CURRENT_JOB is not None and CURRENT_JOB.active
        if not busy and time.monotonic() - LAST_REQUEST > IDLE_TIMEOUT:
            print("Idle for a while; stopping Disk Scout.")
            server.shutdown()
            return


def wait_for_process(pid: int) -> None:
    """Return once process `pid` has exited."""
    if WINDOWS:
        import ctypes

        synchronize, infinite = 0x00100000, 0xFFFFFFFF
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel32.OpenProcess.restype = ctypes.c_void_p
        kernel32.WaitForSingleObject.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
        handle = kernel32.OpenProcess(synchronize, False, pid)
        if handle:
            kernel32.WaitForSingleObject(handle, infinite)
        return
    while True:
        try:
            os.kill(pid, 0)
        except ProcessLookupError:
            return
        except PermissionError:
            pass
        time.sleep(2)


def exit_with(server: ThreadingHTTPServer, pid: int) -> None:
    wait_for_process(pid)
    # The process that read this server's output is usually the one that just exited, so
    # writing to stdout now would fail on the broken pipe. Make print() a no-op instead.
    sys.stdout = sys.stderr = None
    server.shutdown()


def main() -> None:
    parser = argparse.ArgumentParser(description="Disk Scout: explore what's using your disk space.")
    parser.add_argument("--port", type=int, default=DEFAULT_PORT)
    parser.add_argument("--no-browser", action="store_true", help="don't open a browser window")
    parser.add_argument(
        "--background",
        action="store_true",
        help=f"quiet mode for the launcher app: stop after {IDLE_TIMEOUT // 60} idle minutes",
    )
    parser.add_argument(
        "--exit-with",
        type=int,
        metavar="PID",
        help="stop when this process exits (used by the Windows app), instead of after idle minutes",
    )
    args = parser.parse_args()
    url = f"http://{HOST}:{args.port}"

    try:
        server = ThreadingHTTPServer((HOST, args.port), DiskScoutHandler)
    except OSError:
        if already_running(url):
            print(f"Disk Scout is already running at {url}")
            if not args.no_browser:
                webbrowser.open(url)
            return
        raise
    server.daemon_threads = True
    server.background = args.background
    CACHE.load()

    print(f"Disk Scout is running at {url}")
    if args.exit_with:
        threading.Thread(target=exit_with, args=(server, args.exit_with), daemon=True).start()
    elif args.background:
        threading.Thread(target=watch_for_idle, args=(server,), daemon=True).start()
    else:
        print("Press Ctrl+C to stop the server.")
    if not args.no_browser:
        threading.Timer(0.6, webbrowser.open, args=(url,)).start()
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\nStopping Disk Scout.")
    finally:
        server.server_close()
        with STATE_LOCK:
            if CURRENT_JOB is not None:
                CURRENT_JOB.cancel_event.set()
        SCANNER.shutdown(wait=True, cancel_futures=True)


if __name__ == "__main__":
    main()

"""Windows file-system helpers for app.py, using only the standard library (ctypes).

os.scandir() on Windows reports no file IDs or link counts, and calling os.lstat()
on every file to get them opens each file (about 0.3 ms each). Windows hard-links
most of System32 into WinSxS, so without IDs the Windows folder would be counted
several times over. This module reads each folder once with
GetFileInformationByHandleEx(FileIdBothDirectoryInfo), which returns every entry's
allocated size, attributes, reparse tag and file ID in one pass.
"""

from __future__ import annotations

import ctypes
import os
import string
import struct
import subprocess
from ctypes import wintypes

kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)

kernel32.CreateFileW.argtypes = [
    wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, wintypes.LPVOID,
    wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE,
]
kernel32.CreateFileW.restype = wintypes.HANDLE
kernel32.GetFileInformationByHandleEx.argtypes = [wintypes.HANDLE, ctypes.c_int, wintypes.LPVOID, wintypes.DWORD]
kernel32.GetFileInformationByHandleEx.restype = wintypes.BOOL
kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
kernel32.CloseHandle.restype = wintypes.BOOL
kernel32.GetLogicalDrives.restype = wintypes.DWORD
kernel32.GetDriveTypeW.argtypes = [wintypes.LPCWSTR]
kernel32.GetDriveTypeW.restype = wintypes.UINT
kernel32.GetVolumePathNameW.argtypes = [wintypes.LPCWSTR, wintypes.LPWSTR, wintypes.DWORD]
kernel32.GetVolumePathNameW.restype = wintypes.BOOL
kernel32.GetVolumeInformationW.argtypes = [
    wintypes.LPCWSTR, wintypes.LPWSTR, wintypes.DWORD, wintypes.LPDWORD,
    wintypes.LPDWORD, wintypes.LPDWORD, wintypes.LPWSTR, wintypes.DWORD,
]
kernel32.GetVolumeInformationW.restype = wintypes.BOOL
kernel32.SetErrorMode.argtypes = [wintypes.UINT]
kernel32.SetErrorMode.restype = wintypes.UINT

INVALID_HANDLE_VALUE = wintypes.HANDLE(-1).value
FILE_LIST_DIRECTORY = 0x0001
FILE_SHARE_ALL = 0x0001 | 0x0002 | 0x0004
OPEN_EXISTING = 3
FILE_FLAG_BACKUP_SEMANTICS = 0x02000000  # required to open a directory
FILE_ID_BOTH_DIRECTORY_INFO = 10
FILE_ID_BOTH_DIRECTORY_RESTART_INFO = 11
ERROR_FILE_NOT_FOUND = 2
ERROR_NO_MORE_FILES = 18
# Filesystems that can't list with file IDs (some network shares) answer with one of these.
UNSUPPORTED = {1, 50, 87, 124}  # invalid function, not supported, invalid parameter, invalid level

FILE_ATTRIBUTE_DIRECTORY = 0x10
FILE_ATTRIBUTE_REPARSE_POINT = 0x400
# Symbolic links, junctions and volume mount points are "name surrogates": they point
# somewhere else and are never followed. Cloud-file folders (OneDrive) are reparse
# points too, but not name surrogates, so they're walked like normal folders.
NAME_SURROGATE_BIT = 0x20000000

FILETIME_UNIX_EPOCH = 116444736000000000  # 1970-01-01 in 100 ns ticks since 1601
BUFFER_SIZE = 64 * 1024

# FILE_ID_BOTH_DIR_INFO (x64 and x86 have the same layout): NextEntryOffset, FileIndex,
# CreationTime, LastAccessTime, LastWriteTime, ChangeTime, EndOfFile, AllocationSize,
# FileAttributes, FileNameLength, EaSize (the reparse tag for reparse points),
# ShortNameLength, ShortName[12], FileId, then FileName at byte 104.
ENTRY = struct.Struct("<I4x16xq8xqqIII28xq")
NAME_OFFSET = ENTRY.size  # 104

DRIVE_NAMES = {2: "USB Drive", 3: "Local Disk", 4: "Network Drive", 5: "CD Drive", 6: "RAM Disk"}

# Don't let an empty card reader or disc drive pop up "There is no disk in the drive".
kernel32.SetErrorMode(0x0001 | 0x8000)  # SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX


def extended_path(path: str) -> str:
    """Prefix an absolute path with \\\\?\\ so folders deeper than 260 characters open."""
    if path.startswith("\\\\?\\"):
        return path
    if path.startswith("\\\\"):
        return "\\\\?\\UNC\\" + path[2:]
    return "\\\\?\\" + path


def is_link(attributes: int, reparse_tag: int) -> bool:
    return bool(attributes & FILE_ATTRIBUTE_REPARSE_POINT and reparse_tag & NAME_SURROGATE_BIT)


def stat_is_link(info: os.stat_result) -> bool:
    """True for a symbolic link, junction or mount point (from os.lstat)."""
    return is_link(getattr(info, "st_file_attributes", 0), getattr(info, "st_reparse_tag", 0))


def entry_kind(attributes: int, reparse_tag: int) -> str:
    if is_link(attributes, reparse_tag):
        return "link"
    if attributes & FILE_ATTRIBUTE_DIRECTORY:
        return "folder"
    return "file"


def _error(path: str, code: int) -> OSError:
    return OSError(None, ctypes.FormatError(code).strip(), path, code)


def list_entries(path: str) -> list[tuple[str, int, int, float, int, int]]:
    """Read one folder: (name, attributes, allocated bytes, modified, file ID, reparse tag) per entry.

    Allocated bytes are what the file takes on disk, as Explorer's "Size on disk" shows:
    0 for OneDrive files that are only in the cloud, and less than the length for
    compressed and sparse files.
    """
    handle = kernel32.CreateFileW(
        extended_path(path), FILE_LIST_DIRECTORY, FILE_SHARE_ALL, None,
        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, None,
    )
    if handle == INVALID_HANDLE_VALUE or handle is None:
        raise _error(path, ctypes.get_last_error())
    entries = []
    try:
        buffer = ctypes.create_string_buffer(BUFFER_SIZE)
        info_class = FILE_ID_BOTH_DIRECTORY_RESTART_INFO
        while True:
            if not kernel32.GetFileInformationByHandleEx(handle, info_class, buffer, BUFFER_SIZE):
                code = ctypes.get_last_error()
                if code == ERROR_NO_MORE_FILES:
                    break
                if info_class == FILE_ID_BOTH_DIRECTORY_RESTART_INFO:
                    if code == ERROR_FILE_NOT_FOUND:
                        break  # an empty drive root has no "." or ".." either
                    if code in UNSUPPORTED:
                        return _list_with_scandir(path)
                raise _error(path, code)
            info_class = FILE_ID_BOTH_DIRECTORY_INFO
            offset = 0
            while True:
                next_offset, written, _length, allocated, attributes, name_length, ea_size, file_id = (
                    ENTRY.unpack_from(buffer, offset)
                )
                start = offset + NAME_OFFSET
                name = buffer[start:start + name_length].decode("utf-16-le", "surrogatepass")
                if name != "." and name != "..":
                    tag = ea_size if attributes & FILE_ATTRIBUTE_REPARSE_POINT else 0
                    modified = (written - FILETIME_UNIX_EPOCH) / 10_000_000
                    entries.append((name, attributes, max(0, allocated), modified, file_id, tag))
                if not next_offset:
                    break
                offset += next_offset
    finally:
        kernel32.CloseHandle(handle)
    return entries


def _list_with_scandir(path: str) -> list[tuple[str, int, int, float, int, int]]:
    """Fallback for filesystems without file IDs: logical sizes, and no hard-link detection."""
    entries = []
    with os.scandir(path) as iterator:
        for item in iterator:
            try:
                info = item.stat(follow_symlinks=False)
            except OSError:
                continue
            attributes = getattr(info, "st_file_attributes", 0)
            tag = getattr(info, "st_reparse_tag", 0)
            entries.append((item.name, attributes, max(0, info.st_size), info.st_mtime, 0, tag))
    return entries


def volume_root(path: str) -> str | None:
    buffer = ctypes.create_unicode_buffer(32768)
    if not kernel32.GetVolumePathNameW(path, buffer, len(buffer)):
        return None
    return buffer.value


def _volume_information(root: str) -> tuple[str, str] | None:
    label = ctypes.create_unicode_buffer(261)
    filesystem = ctypes.create_unicode_buffer(261)
    if not kernel32.GetVolumeInformationW(root, label, len(label), None, None, None, filesystem, len(filesystem)):
        return None
    return label.value, filesystem.value


def has_unique_file_ids(path: str) -> bool:
    """True on NTFS and ReFS, where a file ID identifies a file (and its hard links) on the volume."""
    root = volume_root(path)
    info = _volume_information(root) if root else None
    return bool(info and info[1].upper() in ("NTFS", "REFS"))


def drives() -> list[dict]:
    """Drive letters that are ready, named the way Explorer names them, e.g. "Local Disk (C:)"."""
    mask = kernel32.GetLogicalDrives()
    found = []
    for index, letter in enumerate(string.ascii_uppercase):
        if not mask >> index & 1:
            continue
        root = f"{letter}:\\"
        kind = kernel32.GetDriveTypeW(root)
        if kind not in DRIVE_NAMES:
            continue
        label = ""
        if kind != 4:  # asking a disconnected network drive for its label can hang
            info = _volume_information(root)
            if info is None:
                continue  # no disc or card inserted
            label = info[0]
        found.append({"name": f"{label or DRIVE_NAMES[kind]} ({letter}:)", "path": root})
    return found


def reveal(path: str) -> None:
    """Open an Explorer window with the item selected."""
    # Explorer parses its own command line: /select, then the quoted path. Windows paths
    # can't contain quotes, so quoting by hand is safe and keeps commas in names intact.
    subprocess.Popen(f'explorer.exe /select,"{os.path.normpath(path)}"', close_fds=True)

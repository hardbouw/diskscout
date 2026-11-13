use std::path::{Path, PathBuf};

use rustix::fs::FileType;
use rustix::io::Errno;

use crate::cache::SizeCache;
use crate::fsutil::{disk_bytes, errno_message, file_type, for_each_item};
use crate::mounts::{Boundary, Crossing, MountTable};

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum EntryKind {
    Folder,
    File,
    Link,
    Other,
    Unknown,
}

#[derive(Debug, Clone, PartialEq)]
pub struct Entry {
    pub name: String,
    pub path: PathBuf,
    pub kind: EntryKind,
    pub bytes: Option<i64>,
    pub sized_at: Option<f64>,
    /// Seconds since 1970.
    pub modified: Option<i64>,
    pub error: Option<String>,
    /// Set for folders a scan from here won't count, such as `/proc` or another drive.
    pub not_counted: Option<Crossing>,
}

pub fn display_name(path: &Path) -> String {
    if path == Path::new("/") {
        "Computer".into()
    } else {
        path.file_name().map(|n| n.to_string_lossy().into_owned()).unwrap_or_default()
    }
}

/// Lists a folder without following symbolic links, filling in remembered folder sizes.
/// With a mount table, subfolders that a scan from here won't count are marked.
pub fn list_directory(path: &Path, cache: &SizeCache, mounts: Option<&MountTable>) -> Result<Vec<Entry>, String> {
    let remembered = cache.children(path);
    let boundary = match (mounts, rustix::fs::lstat(path)) {
        (Some(mounts), Ok(info)) => Some(Boundary::new(Some(mounts), path, info.st_dev as u64)),
        _ => None,
    };
    let mut entries = vec![];
    let result = for_each_item(path, |name, info| {
        let display = name.to_string_lossy().into_owned();
        let child = path.join(name);
        let Some(info) = info else {
            entries.push(Entry {
                name: display, path: child, kind: EntryKind::Unknown, bytes: None, sized_at: None,
                modified: None, error: Some("Couldn't be read".into()), not_counted: None,
            });
            return;
        };
        let mut bytes = Some(disk_bytes(info));
        let mut sized_at = None;
        let mut not_counted = None;
        let kind = match file_type(info) {
            FileType::Symlink => EntryKind::Link,
            FileType::Directory => {
                let known = remembered.get(&display);
                bytes = known.map(|k| k.bytes);
                sized_at = known.map(|k| k.at);
                not_counted = boundary.as_ref()
                    .map(|b| b.classify(&child, info.st_dev as u64))
                    .filter(|c| *c != Crossing::Walk);
                EntryKind::Folder
            }
            FileType::RegularFile => EntryKind::File,
            _ => EntryKind::Other,
        };
        entries.push(Entry {
            name: display, path: child, kind, bytes, sized_at, modified: Some(info.st_mtime as i64), error: None,
            not_counted,
        });
    });
    match result {
        Ok(()) => Ok(entries),
        Err(Errno::ACCESS | Errno::PERM) => Err(
            "You don't have permission to open this folder. It belongs to another user or the system.".into()),
        Err(error) => Err(errno_message(error)),
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::fsutil::now;

    #[test]
    fn lists_kinds_and_remembered_sizes() {
        let dir = tempfile::tempdir().unwrap();
        std::fs::create_dir(dir.path().join("sub")).unwrap();
        std::fs::create_dir(dir.path().join("unsized")).unwrap();
        std::fs::write(dir.path().join("file"), vec![0u8; 8192]).unwrap();
        std::os::unix::fs::symlink("file", dir.path().join("link")).unwrap();
        let cache = SizeCache::new(dir.path().join("none.json"));
        cache.put(&dir.path().join("sub"), 4242, now());

        let mut entries = list_directory(dir.path(), &cache, None).unwrap();
        entries.sort_by(|a, b| a.name.cmp(&b.name));
        let kinds: Vec<_> = entries.iter().map(|e| (e.name.as_str(), e.kind)).collect();
        assert_eq!(kinds, vec![
            ("file", EntryKind::File), ("link", EntryKind::Link),
            ("sub", EntryKind::Folder), ("unsized", EntryKind::Folder),
        ]);
        assert_eq!(entries[2].bytes, Some(4242));
        assert_eq!(entries[3].bytes, None);
        assert!(entries[0].bytes.unwrap() >= 8192);
        assert!(list_directory(&dir.path().join("missing"), &cache, None).is_err());
    }

    #[test]
    fn names_the_root_computer() {
        assert_eq!(display_name(Path::new("/")), "Computer");
        assert_eq!(display_name(Path::new("/home/me")), "me");
    }
}

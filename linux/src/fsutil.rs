use std::ffi::OsStr;
use std::os::unix::ffi::OsStrExt;
use std::path::{Path, PathBuf};

use rustix::fs::{AtFlags, Dir, FileType, Mode, OFlags, Stat, CWD};
use rustix::io::Errno;

/// Automatic scans reuse subfolder totals newer than this.
pub const REUSE_SECONDS: f64 = 15.0 * 60.0;
/// Remembered sizes older than this are forgotten.
pub const CACHE_MAX_AGE: f64 = 30.0 * 24.0 * 3600.0;

/// The cache and the web version key folders by text, so names that aren't valid UTF-8
/// are stored with replacement characters. Walking always uses the real bytes.
pub fn path_key(path: &Path) -> String {
    path.to_string_lossy().into_owned()
}

/// Splits a path into its parent folder and name, the way the cache file stores it.
pub fn split_path(path: &Path) -> (String, String) {
    if path == Path::new("/") {
        return (String::new(), "/".into());
    }
    let parent = path.parent().map(path_key).unwrap_or_default();
    let name = path.file_name().map(|n| n.to_string_lossy().into_owned()).unwrap_or_default();
    (parent, name)
}

pub fn parent_path(path: &Path) -> Option<PathBuf> {
    if path == Path::new("/") { None } else { path.parent().map(Path::to_path_buf) }
}

/// How many levels `path` sits below `base`, or None when it is outside it.
pub fn relative_depth(path: &Path, base: &Path) -> Option<usize> {
    path.strip_prefix(base).ok().map(|rest| rest.components().count())
}

/// Allocated bytes on disk, which is what actually uses space.
pub fn disk_bytes(info: &Stat) -> i64 {
    (info.st_blocks as i64).saturating_mul(512).max(0)
}

pub fn file_type(info: &Stat) -> FileType {
    FileType::from_raw_mode(info.st_mode as _)
}

pub fn errno_message(error: Errno) -> String {
    std::io::Error::from(error).to_string()
}

/// Calls `body` with each name in a directory and its lstat information.
/// Returns the error when the directory itself can't be read.
pub fn for_each_item(path: &Path, mut body: impl FnMut(&OsStr, Option<&Stat>)) -> Result<(), Errno> {
    let fd = rustix::fs::openat(
        CWD, path, OFlags::RDONLY | OFlags::DIRECTORY | OFlags::CLOEXEC, Mode::empty())?;
    let mut dir = Dir::read_from(&fd)?;
    while let Some(entry) = dir.read() {
        let entry = entry?;
        let name = entry.file_name();
        let bytes = name.to_bytes();
        if bytes == b"." || bytes == b".." { continue; }
        let info = rustix::fs::statat(&fd, name, AtFlags::SYMLINK_NOFOLLOW).ok();
        body(OsStr::from_bytes(bytes), info.as_ref());
    }
    Ok(())
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct VolumeInfo {
    pub total: i64,
    pub available: i64,
}

/// Size and free space of the filesystem holding `path`, as GNOME Files reports them.
pub fn volume_info(path: &Path) -> Option<VolumeInfo> {
    let info = rustix::fs::statvfs(path).ok()?;
    let total = (info.f_blocks as i64).saturating_mul(info.f_frsize as i64);
    if total <= 0 { return None; }
    Some(VolumeInfo { total, available: (info.f_bavail as i64).saturating_mul(info.f_frsize as i64) })
}

pub fn now() -> f64 {
    std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map(|d| d.as_secs_f64())
        .unwrap_or(0.0)
}

pub fn home_dir() -> PathBuf {
    std::env::var_os("HOME").filter(|h| !h.is_empty()).map(PathBuf::from).unwrap_or_else(|| "/".into())
}

/// `$XDG_<kind>_HOME`, or `~/<fallback>` when it isn't set to an absolute path.
pub fn xdg_dir(variable: &str, fallback: &str) -> PathBuf {
    std::env::var_os(variable)
        .map(PathBuf::from)
        .filter(|p| p.is_absolute())
        .unwrap_or_else(|| home_dir().join(fallback))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn splits_paths_like_the_cache_file() {
        assert_eq!(split_path(Path::new("/")), ("".into(), "/".into()));
        assert_eq!(split_path(Path::new("/home")), ("/".into(), "home".into()));
        assert_eq!(split_path(Path::new("/home/a/b")), ("/home/a".into(), "b".into()));
    }

    #[test]
    fn measures_relative_depth() {
        let base = Path::new("/home/a");
        assert_eq!(relative_depth(Path::new("/home/a"), base), Some(0));
        assert_eq!(relative_depth(Path::new("/home/a/b/c"), base), Some(2));
        assert_eq!(relative_depth(Path::new("/home/ab"), base), None);
        assert_eq!(relative_depth(Path::new("/x"), Path::new("/")), Some(1));
    }

    #[test]
    fn lists_names_without_following_links() {
        let dir = tempfile::tempdir().unwrap();
        std::fs::write(dir.path().join("file"), b"hello").unwrap();
        std::os::unix::fs::symlink("/", dir.path().join("link")).unwrap();
        let mut seen = vec![];
        for_each_item(dir.path(), |name, info| {
            seen.push((name.to_string_lossy().into_owned(), file_type(info.unwrap())));
        }).unwrap();
        seen.sort_by(|a, b| a.0.cmp(&b.0));
        assert_eq!(seen, vec![("file".into(), FileType::RegularFile), ("link".into(), FileType::Symlink)]);
        assert!(for_each_item(&dir.path().join("missing"), |_, _| {}).is_err());
    }
}

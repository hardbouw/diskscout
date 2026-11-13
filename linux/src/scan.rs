use std::collections::HashSet;
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering};
use std::sync::{mpsc, Arc, Mutex};

use rustix::fs::FileType;

use crate::cache::SizeCache;
use crate::fsutil::{disk_bytes, errno_message, file_type, for_each_item, now, relative_depth, REUSE_SECONDS};
use crate::mounts::{Boundary, MountTable};

#[derive(Debug, Clone, PartialEq)]
pub enum ScanStatus {
    Queued,
    Scanning,
    Done,
    Cancelled,
    Failed(String),
}

#[derive(Debug, Clone, PartialEq)]
pub struct ScanSnapshot {
    pub id: u64,
    pub path: PathBuf,
    pub depth: usize,
    pub status: ScanStatus,
    pub scanned: u64,
    pub errors: u64,
    pub current: Option<PathBuf>,
}

impl ScanSnapshot {
    pub fn is_active(&self) -> bool {
        matches!(self.status, ScanStatus::Queued | ScanStatus::Scanning)
    }

    /// True when this scan will produce sizes for the subfolders of `other`.
    pub fn covers(&self, other: &Path) -> bool {
        relative_depth(other, &self.path).is_some_and(|level| level < self.depth)
    }
}

struct Pending {
    path: PathBuf,
    bytes: i64,
}

struct Frame {
    path: PathBuf,
    depth: usize,
    total: i64,
    pending: Vec<Pending>,
}

/// One folder-size calculation. Runs on the scan thread; read progress with `snapshot`.
pub struct ScanJob {
    pub id: u64,
    pub path: PathBuf,
    pub depth: usize,
    pub force: bool,
    published: Mutex<ScanSnapshot>,
    cancelled: AtomicBool,
}

static NEXT_ID: AtomicU64 = AtomicU64::new(1);

impl ScanJob {
    pub fn new(path: PathBuf, depth: usize, force: bool) -> Arc<Self> {
        let id = NEXT_ID.fetch_add(1, Ordering::Relaxed);
        let published = ScanSnapshot {
            id, path: path.clone(), depth, status: ScanStatus::Queued, scanned: 0, errors: 0, current: None,
        };
        Arc::new(Self { id, path, depth, force, published: Mutex::new(published), cancelled: AtomicBool::new(false) })
    }

    pub fn snapshot(&self) -> ScanSnapshot {
        self.published.lock().unwrap_or_else(|p| p.into_inner()).clone()
    }

    pub fn cancel(&self) {
        self.cancelled.store(true, Ordering::Relaxed);
    }

    pub fn is_cancelled(&self) -> bool {
        self.cancelled.load(Ordering::Relaxed)
    }

    /// Walks the tree depth-first, remembering each folder's total as it completes.
    pub fn run(&self, cache: &SizeCache, mounts: Option<&MountTable>) {
        let mut walker = Walker { job: self, scanned: 0, errors: 0, current: None, seen_hard_links: HashSet::new(), boundary: None };
        if self.is_cancelled() { return walker.publish(Some(ScanStatus::Cancelled)); }
        walker.publish(Some(ScanStatus::Scanning));
        let root = match rustix::fs::lstat(&self.path) {
            Ok(info) => info,
            Err(error) => return walker.publish(Some(ScanStatus::Failed(errno_message(error)))),
        };
        walker.boundary = Some(Boundary::new(mounts, &self.path, root.st_dev as u64));
        let previous_root = cache.get(&self.path);
        let (root_files, root_children) = walker.read_directory(&self.path);
        let mut stack = vec![Frame { path: self.path.clone(), depth: 0, total: disk_bytes(&root) + root_files, pending: root_children }];
        let mut final_status = ScanStatus::Done;

        while let Some(top) = stack.last_mut() {
            if self.is_cancelled() { final_status = ScanStatus::Cancelled; break; }
            if let Some(child) = top.pending.pop() {
                let child_depth = top.depth + 1;
                if child_depth == 1 { walker.current = Some(child.path.clone()); walker.publish(None); }
                if !self.force && let Some(known) = cache.get(&child.path) && now() - known.at < REUSE_SECONDS {
                    top.total += known.bytes;
                    continue;
                }
                let (files, grandchildren) = walker.read_directory(&child.path);
                stack.push(Frame { path: child.path, depth: child_depth, total: child.bytes + files, pending: grandchildren });
                continue;
            }
            let finished = stack.pop().expect("stack isn't empty");
            if finished.depth <= self.depth { cache.put(&finished.path, finished.total, now()); }
            match stack.last_mut() {
                Some(parent) => parent.total += finished.total,
                None => if let Some(previous) = previous_root {
                    cache.adjust_ancestors(&self.path, finished.total - previous.bytes);
                },
            }
        }
        walker.current = None;
        cache.save();
        walker.publish(Some(final_status));
    }
}

struct Walker<'a> {
    job: &'a ScanJob,
    scanned: u64,
    errors: u64,
    current: Option<PathBuf>,
    seen_hard_links: HashSet<(u64, u64)>,
    boundary: Option<Boundary>,
}

impl Walker<'_> {
    fn publish(&self, status: Option<ScanStatus>) {
        let mut published = self.job.published.lock().unwrap_or_else(|p| p.into_inner());
        if let Some(status) = status { published.status = status; }
        published.scanned = self.scanned;
        published.errors = self.errors;
        published.current = self.current.clone();
    }

    /// Sums the files directly inside `path` and lists the subfolders to walk next.
    fn read_directory(&mut self, path: &Path) -> (i64, Vec<Pending>) {
        let mut total = 0;
        let mut subfolders = vec![];
        let readable = for_each_item(path, |name, info| {
            self.scanned += 1;
            if self.scanned.is_multiple_of(2000) { self.publish(None); }
            let Some(info) = info else { self.errors += 1; return };
            match file_type(info) {
                // Symbolic links aren't followed, but their own blocks count, as in `du`
                // (btrfs gives every link 4 kB, which adds up in Flatpak installs).
                FileType::Directory => {
                    let child = path.join(name);
                    if self.boundary.as_mut().is_none_or(|b| b.allows(&child, info.st_dev as u64)) {
                        subfolders.push(Pending { path: child, bytes: disk_bytes(info) });
                    }
                }
                _ => {
                    if info.st_nlink > 1 && !self.seen_hard_links.insert((info.st_dev as u64, info.st_ino as u64)) {
                        return;
                    }
                    total += disk_bytes(info);
                }
            }
        });
        if readable.is_err() { self.errors += 1; }
        (total, subfolders)
    }
}

/// Runs scans one at a time on a background thread, in the order they're started.
pub struct Scanner {
    queue: mpsc::Sender<Arc<ScanJob>>,
}

impl Scanner {
    pub fn start(cache: Arc<SizeCache>) -> Self {
        let (queue, jobs) = mpsc::channel::<Arc<ScanJob>>();
        std::thread::Builder::new()
            .name("diskscout-scan".into())
            .spawn(move || {
                for job in jobs {
                    // Read mounts per scan: drives come and go while the app is open.
                    let mounts = MountTable::load().ok();
                    job.run(&cache, mounts.as_ref());
                }
            })
            .expect("couldn't start the scan thread");
        Self { queue }
    }

    pub fn submit(&self, job: Arc<ScanJob>) {
        let _ = self.queue.send(job);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::fs;

    fn tree() -> tempfile::TempDir {
        let dir = tempfile::tempdir().unwrap();
        let root = dir.path();
        fs::create_dir_all(root.join("a/b/c")).unwrap();
        fs::create_dir_all(root.join("d")).unwrap();
        fs::write(root.join("top"), vec![1u8; 10_000]).unwrap();
        fs::write(root.join("a/one"), vec![1u8; 50_000]).unwrap();
        fs::write(root.join("a/b/c/deep"), vec![1u8; 100_000]).unwrap();
        fs::write(root.join("d/big"), vec![1u8; 200_000]).unwrap();
        fs::hard_link(root.join("d/big"), root.join("a/big-again")).unwrap();
        std::os::unix::fs::symlink(root.join("d"), root.join("a/link-to-d")).unwrap();
        dir
    }

    fn du(path: &Path) -> i64 {
        let out = std::process::Command::new("du").args(["-s", "--block-size=1"]).arg(path).output().unwrap();
        String::from_utf8_lossy(&out.stdout).split_whitespace().next().unwrap().parse().unwrap()
    }

    fn scan(cache: &SizeCache, path: &Path, depth: usize, force: bool) -> ScanSnapshot {
        let job = ScanJob::new(path.to_path_buf(), depth, force);
        job.run(cache, None);
        job.snapshot()
    }

    #[test]
    fn totals_match_du_with_hard_links_counted_once() {
        let dir = tree();
        let cache = SizeCache::new(dir.path().join("cache.json"));
        let snapshot = scan(&cache, dir.path(), 3, true);
        assert_eq!(snapshot.status, ScanStatus::Done);
        assert_eq!(snapshot.errors, 0);
        // du's total is taken before the cache file existed.
        let total = cache.get(dir.path()).unwrap().bytes;
        fs::remove_file(dir.path().join("cache.json")).unwrap();
        assert_eq!(total, du(dir.path()));
    }

    #[test]
    fn depth_limits_what_is_remembered() {
        let dir = tree();
        let cache = SizeCache::new(dir.path().join("cache.json"));
        scan(&cache, dir.path(), 2, true);
        assert!(cache.get(&dir.path().join("a")).is_some());
        assert!(cache.get(&dir.path().join("a/b")).is_some());
        assert!(cache.get(&dir.path().join("a/b/c")).is_none());
        let snapshot = ScanJob::new(dir.path().into(), 2, false).snapshot();
        assert!(snapshot.covers(dir.path()));
        assert!(snapshot.covers(&dir.path().join("a")));
        assert!(!snapshot.covers(&dir.path().join("a/b")));
    }

    #[test]
    fn automatic_scans_reuse_recent_totals_and_forced_ones_dont() {
        let dir = tree();
        let cache = SizeCache::new(dir.path().join("cache.json"));
        let d = dir.path().join("d");
        cache.put(&d, 7, now());
        scan(&cache, dir.path(), 1, false);
        assert_eq!(cache.get(&d).unwrap().bytes, 7);
        scan(&cache, dir.path(), 1, true);
        assert_ne!(cache.get(&d).unwrap().bytes, 7);

        cache.put(&d, 7, now() - REUSE_SECONDS - 1.0);
        scan(&cache, dir.path(), 1, false);
        assert_ne!(cache.get(&d).unwrap().bytes, 7);
    }

    #[test]
    fn rescanning_a_subfolder_adjusts_its_parents() {
        let dir = tree();
        let cache = SizeCache::new(dir.path().join("cache.json"));
        scan(&cache, dir.path(), 3, true);
        let before = cache.get(dir.path()).unwrap().bytes;
        fs::write(dir.path().join("a/b/more"), vec![1u8; 300_000]).unwrap();
        scan(&cache, &dir.path().join("a/b"), 1, true);
        let after = cache.get(dir.path()).unwrap().bytes;
        assert!(after - before >= 300_000, "{before} -> {after}");
    }

    #[test]
    fn cancelled_and_missing_scans_report_it() {
        let dir = tree();
        let cache = SizeCache::new(dir.path().join("cache.json"));
        let job = ScanJob::new(dir.path().into(), 3, true);
        job.cancel();
        job.run(&cache, None);
        assert_eq!(job.snapshot().status, ScanStatus::Cancelled);
        assert!(cache.get(dir.path()).is_none());

        let missing = scan(&cache, &dir.path().join("nope"), 1, true);
        assert!(matches!(missing.status, ScanStatus::Failed(_)));
    }

    #[test]
    fn unreadable_folders_are_counted_as_errors() {
        let dir = tree();
        let locked = dir.path().join("locked");
        fs::create_dir(&locked).unwrap();
        use std::os::unix::fs::PermissionsExt;
        fs::set_permissions(&locked, fs::Permissions::from_mode(0o000)).unwrap();
        let cache = SizeCache::new(dir.path().join("cache.json"));
        let snapshot = scan(&cache, dir.path(), 1, true);
        // Root can read anything, so only check when the folder really is unreadable.
        let unreadable = fs::read_dir(&locked).is_err();
        fs::set_permissions(&locked, fs::Permissions::from_mode(0o755)).unwrap();
        if unreadable {
            assert_eq!(snapshot.errors, 1);
        }
    }

    #[test]
    fn the_scanner_runs_jobs_in_order() {
        let dir = tree();
        let cache = Arc::new(SizeCache::new(dir.path().join("cache.json")));
        let scanner = Scanner::start(cache.clone());
        let first = ScanJob::new(dir.path().join("a"), 1, true);
        let second = ScanJob::new(dir.path().join("d"), 1, true);
        scanner.submit(first.clone());
        scanner.submit(second.clone());
        for _ in 0..500 {
            if second.snapshot().status == ScanStatus::Done { break; }
            std::thread::sleep(std::time::Duration::from_millis(10));
        }
        assert_eq!(first.snapshot().status, ScanStatus::Done);
        assert_eq!(second.snapshot().status, ScanStatus::Done);
    }
}

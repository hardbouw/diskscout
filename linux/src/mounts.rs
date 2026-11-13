//! Which mounts a scan may cross.
//!
//! On Linux the Mac rule of "stay on the starting device" doesn't work: btrfs subvolumes
//! such as `/` and `/home` are one filesystem with different device numbers, and nested
//! subvolumes change device without being mounts. So mount boundaries come from
//! `/proc/self/mountinfo`, and a scan crosses only into the filesystem it started on.

use std::collections::HashMap;
use std::ffi::OsString;
use std::os::unix::ffi::OsStringExt;
use std::path::{Path, PathBuf};

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Mount {
    pub mount_point: PathBuf,
    /// The folder of the filesystem shown at the mount point (a btrfs subvolume, or a bind source).
    pub root: PathBuf,
    pub fstype: String,
    pub source: String,
}

impl Mount {
    /// Pseudo, in-memory, image, FUSE and network filesystems: never walked into.
    pub fn is_virtual(&self) -> bool {
        const SKIPPED: &[&str] = &[
            "proc", "sysfs", "devtmpfs", "devpts", "tmpfs", "ramfs", "cgroup", "cgroup2", "mqueue",
            "bpf", "tracefs", "debugfs", "securityfs", "pstore", "efivarfs", "configfs", "fusectl",
            "hugetlbfs", "autofs", "binfmt_misc", "rpc_pipefs", "nsfs", "squashfs", "overlay",
            "erofs", "iso9660", "nfs", "nfs4", "cifs", "smb3", "9p", "virtiofs",
        ];
        !self.source.starts_with("/dev/")
            || SKIPPED.contains(&self.fstype.as_str())
            || self.fstype.starts_with("fuse")
    }

    fn filesystem(&self) -> (&str, &str) {
        (&self.source, &self.fstype)
    }
}

/// mountinfo escapes space, tab, newline and backslash as `\ooo`.
fn unescape(field: &str) -> OsString {
    let bytes = field.as_bytes();
    let mut out = Vec::with_capacity(bytes.len());
    let mut i = 0;
    while i < bytes.len() {
        if bytes[i] == b'\\' && i + 3 < bytes.len() && bytes[i + 1..i + 4].iter().all(|b| (b'0'..=b'7').contains(b)) {
            let value = (bytes[i + 1] - b'0') as u32 * 64 + (bytes[i + 2] - b'0') as u32 * 8 + (bytes[i + 3] - b'0') as u32;
            out.push(value as u8);
            i += 4;
        } else {
            out.push(bytes[i]);
            i += 1;
        }
    }
    OsString::from_vec(out)
}

#[derive(Debug, Clone, Default)]
pub struct MountTable {
    mounts: Vec<Mount>,
}

impl MountTable {
    pub fn parse(text: &str) -> Self {
        let mut mounts = vec![];
        for line in text.lines() {
            let fields: Vec<&str> = line.split(' ').collect();
            let Some(dash) = fields.iter().position(|f| *f == "-") else { continue };
            if dash < 6 || fields.len() < dash + 3 { continue; }
            mounts.push(Mount {
                root: unescape(fields[3]).into(),
                mount_point: unescape(fields[4]).into(),
                fstype: fields[dash + 1].to_string(),
                source: unescape(fields[dash + 2]).to_string_lossy().into_owned(),
            });
        }
        Self { mounts }
    }

    pub fn load() -> std::io::Result<Self> {
        Ok(Self::parse(&std::fs::read_to_string("/proc/self/mountinfo")?))
    }

    pub fn mounts(&self) -> &[Mount] {
        &self.mounts
    }

    /// The mount that `path` lives on (later entries cover earlier ones at the same point).
    pub fn containing(&self, path: &Path) -> Option<&Mount> {
        self.mounts
            .iter()
            .filter(|m| path.starts_with(&m.mount_point))
            .max_by_key(|m| m.mount_point.as_os_str().len())
            .and_then(|best| self.mounts.iter().rev().find(|m| m.mount_point == best.mount_point))
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Crossing {
    /// Part of the same filesystem: counted.
    Walk,
    /// A pseudo, in-memory, image, FUSE or network filesystem: never counted.
    Virtual,
    /// Another drive or partition: counted only when opened and calculated on its own.
    OtherFilesystem,
    /// The same files shown a second time (a bind mount): not counted again.
    Duplicate,
}

impl Crossing {
    /// The size column's label for a folder a scan won't enter, with its explanation.
    pub fn label(self) -> Option<(&'static str, &'static str)> {
        match self {
            Crossing::Walk => None,
            Crossing::Virtual => Some(("Not on disk", "A system or virtual filesystem: it doesn't use disk space, so it isn't counted.")),
            Crossing::OtherFilesystem => Some(("Other drive", "Another drive or partition. Open it to calculate its size; it isn't counted here.")),
            Crossing::Duplicate => Some(("Shown twice", "These files also appear in another folder (a bind mount), so they're counted only once.")),
        }
    }
}

/// Decides, during one scan, whether a subfolder may be entered.
pub struct Boundary {
    /// Mount points, with the mount visible at each.
    points: HashMap<PathBuf, Mount>,
    origin: Option<(String, String)>,
    /// Filesystem folders already being counted by this scan, by source.
    visited: Vec<(String, PathBuf)>,
    /// Without a mount table, fall back to the Mac rule: stay on the starting device.
    fallback_device: Option<u64>,
}

impl Boundary {
    pub fn new(table: Option<&MountTable>, start: &Path, start_device: u64) -> Self {
        let Some(table) = table.filter(|t| !t.mounts.is_empty()) else {
            return Self { points: HashMap::new(), origin: None, visited: vec![], fallback_device: Some(start_device) };
        };
        let mut points = HashMap::new();
        for mount in table.mounts() {
            points.insert(mount.mount_point.clone(), mount.clone());
        }
        let mut origin = None;
        let mut visited = vec![];
        if let Some(home) = table.containing(start) {
            origin = Some((home.source.clone(), home.fstype.clone()));
            let inside = start.strip_prefix(&home.mount_point).unwrap_or(Path::new(""));
            visited.push((home.source.clone(), home.root.join(inside)));
        }
        Self { points, origin, visited, fallback_device: None }
    }

    /// How a scan from the starting folder treats `dir`, a folder on device `device`.
    pub fn classify(&self, dir: &Path, device: u64) -> Crossing {
        if let Some(start_device) = self.fallback_device {
            return if device == start_device { Crossing::Walk } else { Crossing::OtherFilesystem };
        }
        let Some(mount) = self.points.get(dir) else { return Crossing::Walk };
        if mount.is_virtual() { return Crossing::Virtual; }
        let Some(origin) = &self.origin else { return Crossing::OtherFilesystem };
        if mount.filesystem() != (origin.0.as_str(), origin.1.as_str()) { return Crossing::OtherFilesystem; }
        // A bind mount, or a btrfs subvolume shown twice, would count the same bytes again.
        let overlaps = self.visited.iter().any(|(source, root)| {
            *source == mount.source && (mount.root.starts_with(root) || root.starts_with(&mount.root))
        });
        if overlaps { Crossing::Duplicate } else { Crossing::Walk }
    }

    /// Whether the scan should walk into `dir`; remembers the mounts it crosses.
    pub fn allows(&mut self, dir: &Path, device: u64) -> bool {
        let crossing = self.classify(dir, device);
        if crossing == Crossing::Walk && let Some(mount) = self.points.get(dir) {
            self.visited.push((mount.source.clone(), mount.root.clone()));
        }
        crossing == Crossing::Walk
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// This machine: Fedora 45 with `/` and `/home` as subvolumes of one btrfs filesystem.
    const FEDORA_BTRFS: &str = "\
23 1 0:39 /root / rw,relatime shared:1 - btrfs /dev/sda3 rw,seclabel,compress=zstd:1,subvol=/root
24 23 0:22 / /sys rw,nosuid shared:2 - sysfs sysfs rw
25 23 0:23 / /proc rw,nosuid shared:3 - proc proc rw
26 23 0:5 / /dev rw,nosuid shared:4 - devtmpfs devtmpfs rw
27 23 0:24 / /run rw,nosuid shared:5 - tmpfs tmpfs rw
60 23 0:53 /home /home rw,relatime shared:30 - btrfs /dev/sda3 rw,seclabel,compress=zstd:1,subvol=/home
61 23 8:2 / /boot rw,relatime shared:31 - ext4 /dev/sda2 rw
62 61 8:1 / /boot/efi rw,relatime shared:32 - vfat /dev/sda1 rw
70 23 7:3 / /var/lib/snapd/snap/core22/3129 ro,nodev shared:40 - squashfs /dev/loop3 ro
80 27 0:60 / /run/user/1000/gvfs rw,nosuid shared:50 - fuse.gvfsd-fuse gvfsd-fuse rw
81 27 0:61 / /run/user/1000/doc rw,nosuid shared:51 - fuse.portal portal rw
";

    const EXT4_WITH_BINDS: &str = "\
20 1 8:1 / / rw - ext4 /dev/nvme0n1p2 rw
21 20 8:1 /srv/data /mnt/data\\040copy rw - ext4 /dev/nvme0n1p2 rw
22 20 8:17 / /media/usb rw - exfat /dev/sdb1 rw
23 20 0:40 / /mnt/share rw - cifs //nas/share rw
";

    fn table(text: &str) -> MountTable {
        MountTable::parse(text)
    }

    #[test]
    fn parses_mountinfo_and_escapes() {
        let t = table(EXT4_WITH_BINDS);
        assert_eq!(t.mounts().len(), 4);
        assert_eq!(t.mounts()[1].mount_point, PathBuf::from("/mnt/data copy"));
        assert_eq!(t.mounts()[1].root, PathBuf::from("/srv/data"));
        assert_eq!(t.mounts()[3].fstype, "cifs");
        assert_eq!(t.containing(Path::new("/mnt/data copy/x")).unwrap().root, PathBuf::from("/srv/data"));
        assert_eq!(t.containing(Path::new("/mnt/data")).unwrap().mount_point, PathBuf::from("/"));
    }

    #[test]
    fn computer_scan_includes_home_subvolume_only() {
        let t = table(FEDORA_BTRFS);
        let mut b = Boundary::new(Some(&t), Path::new("/"), 39);
        assert!(b.allows(Path::new("/home"), 53));
        // A nested subvolume isn't a mount, so it's walked even though its device differs.
        assert!(b.allows(Path::new("/var/lib/machines"), 56));
        for skipped in ["/sys", "/proc", "/dev", "/run", "/boot", "/var/lib/snapd/snap/core22/3129"] {
            assert!(!b.allows(Path::new(skipped), 1), "{skipped}");
        }
    }

    #[test]
    fn scans_starting_elsewhere_stay_on_that_filesystem() {
        let t = table(FEDORA_BTRFS);
        let mut b = Boundary::new(Some(&t), Path::new("/boot"), 2);
        assert!(!b.allows(Path::new("/boot/efi"), 3));
        let mut b = Boundary::new(Some(&t), Path::new("/run/user/1000"), 24);
        assert!(!b.allows(Path::new("/run/user/1000/gvfs"), 60));
    }

    #[test]
    fn bind_mounts_of_scanned_folders_are_skipped() {
        let t = table(EXT4_WITH_BINDS);
        let mut b = Boundary::new(Some(&t), Path::new("/"), 1);
        assert!(!b.allows(Path::new("/mnt/data copy"), 1));
        assert!(!b.allows(Path::new("/media/usb"), 9));
        assert!(!b.allows(Path::new("/mnt/share"), 10));
        // Starting inside the bind source, a bind of a folder containing it is skipped too.
        let mut b = Boundary::new(Some(&t), Path::new("/mnt/data copy"), 1);
        assert!(b.allows(Path::new("/mnt/data copy/sub"), 1));
    }

    #[test]
    fn classifies_folders_for_the_listing() {
        let t = table(FEDORA_BTRFS);
        let b = Boundary::new(Some(&t), Path::new("/"), 39);
        assert_eq!(b.classify(Path::new("/usr"), 39), Crossing::Walk);
        assert_eq!(b.classify(Path::new("/home"), 53), Crossing::Walk);
        assert_eq!(b.classify(Path::new("/proc"), 1), Crossing::Virtual);
        assert_eq!(b.classify(Path::new("/boot"), 2), Crossing::OtherFilesystem);
        let t = table(EXT4_WITH_BINDS);
        let b = Boundary::new(Some(&t), Path::new("/"), 1);
        assert_eq!(b.classify(Path::new("/mnt/data copy"), 1), Crossing::Duplicate);
        // From /mnt the bind's source (/srv/data) isn't part of the scan, so it's counted once there.
        let b = Boundary::new(Some(&t), Path::new("/mnt"), 1);
        assert_eq!(b.classify(Path::new("/mnt/data copy"), 1), Crossing::Walk);
    }

    #[test]
    fn falls_back_to_device_numbers_without_a_table() {
        let mut b = Boundary::new(None, Path::new("/"), 39);
        assert!(b.allows(Path::new("/var"), 39));
        assert!(!b.allows(Path::new("/home"), 53));
    }
}

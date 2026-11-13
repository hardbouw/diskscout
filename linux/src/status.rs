//! Status and size wording, the same as the Mac app's.

use std::path::Path;

use crate::listing::{display_name, Entry, EntryKind};
use crate::scan::{ScanSnapshot, ScanStatus};

pub fn format_age(seconds: f64, now: f64) -> String {
    let elapsed = (now - seconds).max(0.0);
    if elapsed < 60.0 { return "just now".into(); }
    let minutes = (elapsed / 60.0).round() as i64;
    if minutes < 60 { return format!("{minutes} min ago"); }
    let hours = (minutes as f64 / 60.0).round() as i64;
    if hours < 24 { return format!("{hours} h ago"); }
    let days = (hours as f64 / 24.0).round() as i64;
    format!("{days} day{} ago", if days == 1 { "" } else { "s" })
}

/// 1234567 → "1,234,567".
pub fn group_digits(value: u64) -> String {
    let digits = value.to_string();
    let mut out = String::with_capacity(digits.len() + digits.len() / 3);
    for (i, ch) in digits.chars().enumerate() {
        if i > 0 && (digits.len() - i).is_multiple_of(3) { out.push(','); }
        out.push(ch);
    }
    out
}

fn plural(count: u64, word: &str) -> String {
    format!("{} {word}{}", group_digits(count), if count == 1 { "" } else { "s" })
}

/// What the folder being shown needs to describe itself.
pub struct FolderState<'a> {
    pub path: &'a Path,
    pub entries: &'a [Entry],
    pub job: Option<&'a ScanSnapshot>,
    pub auto_calculate: bool,
    pub now: f64,
}

impl FolderState<'_> {
    /// Folders that a calculation here will size (not `/proc`, other drives and the like).
    fn folders(&self) -> impl Iterator<Item = &Entry> {
        self.entries.iter().filter(|e| e.kind == EntryKind::Folder && e.not_counted.is_none())
    }

    pub fn has_missing_sizes(&self) -> bool {
        self.folders().any(|e| e.bytes.is_none())
    }

    pub fn job_covers_here(&self) -> bool {
        self.job.is_some_and(|j| j.is_active() && j.covers(self.path))
    }

    pub fn size_label(&self, entry: &Entry) -> String {
        self.size_label_with(entry, crate::format::format_bytes)
    }

    pub fn size_label_with(&self, entry: &Entry, format: impl Fn(i64) -> String) -> String {
        if entry.kind == EntryKind::Folder && entry.bytes.is_none() {
            if let Some((label, _)) = entry.not_counted.and_then(|c| c.label()) {
                return label.into();
            }
            if self.job_covers_here() {
                let current = self.job.and_then(|j| j.current.as_deref());
                return if current == Some(entry.path.as_path()) { "Scanning…" } else { "Waiting…" }.into();
            }
            return "Not calculated".into();
        }
        match entry.bytes {
            None if entry.error.is_some() => "Unavailable".into(),
            None => "—".into(),
            Some(bytes) => format(bytes),
        }
    }

    pub fn status_text(&self) -> String {
        if let Some(job) = self.job.filter(|j| j.is_active()) {
            let checked = format!("{} checked", plural(job.scanned, "item"));
            if job.covers(self.path) {
                if job.status == ScanStatus::Queued { return "Starting folder size calculation…".into(); }
                let current = job.current.as_deref().map(|c| format!(" · {}", display_name(c))).unwrap_or_default();
                return format!("Calculating folder sizes{current} · {checked}…");
            }
            return format!("Calculating sizes in {} in the background · {checked}…", display_name(&job.path));
        }
        if let Some(job) = self.job.filter(|j| j.path == self.path)
            && let ScanStatus::Failed(message) = &job.status
        {
            return message.clone();
        }
        let oldest = self.folders().filter_map(|e| e.sized_at).reduce(f64::min);
        let Some(oldest) = oldest else {
            let has_folders = self.folders().next().is_some();
            return if has_folders && !self.auto_calculate { "Folder sizes aren't calculated yet.".into() } else { String::new() };
        };
        let age = format_age(oldest, self.now);
        let mut text = if self.has_missing_sizes() {
            format!("Some folder sizes are missing. Others calculated {age}.")
        } else {
            format!("Folder sizes calculated {age}.")
        };
        if let Some(job) = self.job
            && job.path == self.path && job.status == ScanStatus::Done && job.errors > 0
        {
            text += &format!(" {} couldn't be read.", plural(job.errors, "item"));
        }
        text
    }

    pub fn shows_access_hint(&self, load_error: bool) -> bool {
        load_error
            || self.job.is_some_and(|j| (j.path == self.path || j.covers(self.path)) && j.errors > 0)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::path::PathBuf;

    fn folder(name: &str, bytes: Option<i64>, at: Option<f64>) -> Entry {
        Entry {
            name: name.into(), path: PathBuf::from("/home/me").join(name), kind: EntryKind::Folder,
            bytes, sized_at: at, modified: None, error: None, not_counted: None,
        }
    }

    fn job(path: &str, status: ScanStatus, current: Option<&str>) -> ScanSnapshot {
        ScanSnapshot {
            id: 1, path: path.into(), depth: 3, status, scanned: 12345, errors: 2,
            current: current.map(PathBuf::from),
        }
    }

    #[test]
    fn formats_ages() {
        assert_eq!(format_age(1000.0, 1030.0), "just now");
        assert_eq!(format_age(0.0, 5.0 * 60.0), "5 min ago");
        assert_eq!(format_age(0.0, 3.0 * 3600.0), "3 h ago");
        assert_eq!(format_age(0.0, 24.0 * 3600.0), "1 day ago");
        assert_eq!(format_age(0.0, 72.0 * 3600.0), "3 days ago");
        assert_eq!(group_digits(1234567), "1,234,567");
        assert_eq!(group_digits(999), "999");
    }

    #[test]
    fn describes_calculations() {
        let entries = vec![folder("a", None, None), folder("b", Some(10), Some(0.0))];
        let path = Path::new("/home/me");
        let scanning = job("/home/me", ScanStatus::Scanning, Some("/home/me/a"));
        let state = FolderState { path, entries: &entries, job: Some(&scanning), auto_calculate: true, now: 600.0 };
        assert_eq!(state.status_text(), "Calculating folder sizes · a · 12,345 items checked…");
        assert_eq!(state.size_label(&entries[0]), "Scanning…");

        let elsewhere = job("/usr", ScanStatus::Scanning, None);
        let state = FolderState { path, entries: &entries, job: Some(&elsewhere), auto_calculate: true, now: 600.0 };
        assert_eq!(state.status_text(), "Calculating sizes in usr in the background · 12,345 items checked…");
        assert_eq!(state.size_label(&entries[0]), "Not calculated");

        let done = job("/home/me", ScanStatus::Done, None);
        let state = FolderState { path, entries: &entries, job: Some(&done), auto_calculate: true, now: 600.0 };
        assert_eq!(state.status_text(), "Some folder sizes are missing. Others calculated 10 min ago. 2 items couldn't be read.");
        assert!(state.shows_access_hint(false));

        let state = FolderState { path, entries: &entries[..1], job: None, auto_calculate: false, now: 600.0 };
        assert_eq!(state.status_text(), "Folder sizes aren't calculated yet.");

        let mut proc_entry = folder("proc", None, None);
        proc_entry.not_counted = Some(crate::mounts::Crossing::Virtual);
        let entries = vec![folder("b", Some(10), Some(0.0)), proc_entry];
        let state = FolderState { path, entries: &entries, job: None, auto_calculate: true, now: 600.0 };
        assert!(!state.has_missing_sizes());
        assert_eq!(state.size_label(&entries[1]), "Not on disk");
        assert_eq!(state.status_text(), "Folder sizes calculated 10 min ago.");
    }
}

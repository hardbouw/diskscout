use std::collections::HashMap;
use std::path::{Path, PathBuf};
use std::sync::Mutex;

use serde_json::{json, Map, Value};

use crate::fsutil::{now, parent_path, path_key, split_path, xdg_dir, CACHE_MAX_AGE};

#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Remembered {
    pub bytes: i64,
    pub at: f64,
}

/// Calculated folder totals, keyed by parent folder then name, saved between launches.
/// Uses the same format as the Mac app and the web version of Disk Scout.
pub struct SizeCache {
    data: Mutex<HashMap<String, HashMap<String, Remembered>>>,
    file: PathBuf,
}

impl SizeCache {
    pub fn new(file: PathBuf) -> Self {
        Self { data: Mutex::new(HashMap::new()), file }
    }

    /// `$XDG_CACHE_HOME/diskscout/sizes.json`.
    pub fn default_file() -> PathBuf {
        xdg_dir("XDG_CACHE_HOME", ".cache").join("diskscout").join("sizes.json")
    }

    pub fn file(&self) -> &Path {
        &self.file
    }

    fn lock(&self) -> std::sync::MutexGuard<'_, HashMap<String, HashMap<String, Remembered>>> {
        self.data.lock().unwrap_or_else(|poisoned| poisoned.into_inner())
    }

    pub fn get(&self, path: &Path) -> Option<Remembered> {
        let (parent, name) = split_path(path);
        self.lock().get(&parent)?.get(&name).copied()
    }

    pub fn children(&self, parent: &Path) -> HashMap<String, Remembered> {
        self.lock().get(&path_key(parent)).cloned().unwrap_or_default()
    }

    pub fn put(&self, path: &Path, bytes: i64, at: f64) {
        let (parent, name) = split_path(path);
        self.lock().entry(parent).or_default().insert(name, Remembered { bytes, at });
    }

    pub fn clear(&self) {
        self.lock().clear();
    }

    /// Keep remembered parent totals roughly right after a subfolder is rescanned.
    pub fn adjust_ancestors(&self, path: &Path, delta: i64) {
        if delta == 0 { return; }
        let mut data = self.lock();
        let mut current = path.to_path_buf();
        while let Some(parent) = parent_path(&current) {
            current = parent;
            let (grandparent, name) = split_path(&current);
            if let Some(value) = data.get_mut(&grandparent).and_then(|c| c.get_mut(&name)) {
                value.bytes = (value.bytes + delta).max(0);
            }
        }
    }

    pub fn load(&self) {
        let Ok(raw) = std::fs::read(&self.file) else { return };
        let Ok(json) = serde_json::from_slice::<Value>(&raw) else { return };
        if json.get("version").and_then(Value::as_i64) != Some(1) { return; }
        let Some(entries) = json.get("entries").and_then(Value::as_object) else { return };
        let cutoff = now() - CACHE_MAX_AGE;
        let mut clean: HashMap<String, HashMap<String, Remembered>> = HashMap::new();
        for (parent, children) in entries {
            let Some(children) = children.as_object() else { continue };
            for (name, value) in children {
                let Some([bytes, at]) = value.as_array().map(Vec::as_slice) else { continue };
                let (Some(bytes), Some(at)) = (bytes.as_f64(), at.as_f64()) else { continue };
                if at >= cutoff {
                    clean.entry(parent.clone()).or_default().insert(name.clone(), Remembered { bytes: bytes as i64, at });
                }
            }
        }
        *self.lock() = clean;
    }

    pub fn save(&self) {
        let entries: Map<String, Value> = self
            .lock()
            .iter()
            .map(|(parent, children)| {
                let children: Map<String, Value> =
                    children.iter().map(|(name, r)| (name.clone(), json!([r.bytes, r.at]))).collect();
                (parent.clone(), Value::Object(children))
            })
            .collect();
        let payload = json!({ "version": 1, "entries": entries }).to_string();
        if let Err(error) = write_atomically(&self.file, payload.as_bytes()) {
            eprintln!("Disk Scout couldn't save remembered sizes: {error}");
        }
    }
}

pub fn write_atomically(file: &Path, contents: &[u8]) -> std::io::Result<()> {
    let dir = file.parent().unwrap_or(Path::new("."));
    std::fs::create_dir_all(dir)?;
    // Unique per write, so a scan finishing while the app quits can't mix up two saves.
    static COUNTER: std::sync::atomic::AtomicU64 = std::sync::atomic::AtomicU64::new(0);
    let n = COUNTER.fetch_add(1, std::sync::atomic::Ordering::Relaxed);
    let name = file.file_name().unwrap_or_default().to_string_lossy();
    let temp = dir.join(format!(".{name}.{}.{n}.tmp", std::process::id()));
    std::fs::write(&temp, contents)?;
    std::fs::rename(&temp, file)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn round_trips_and_forgets_old_entries() {
        let dir = tempfile::tempdir().unwrap();
        let file = dir.path().join("nested/sizes.json");
        let cache = SizeCache::new(file.clone());
        let t = now();
        cache.put(Path::new("/"), 100, t);
        cache.put(Path::new("/home/a"), 40, t);
        cache.put(Path::new("/home/old"), 5, t - CACHE_MAX_AGE - 10.0);
        cache.save();

        let raw: Value = serde_json::from_slice(&std::fs::read(&file).unwrap()).unwrap();
        assert_eq!(raw["version"], 1);
        assert_eq!(raw["entries"]["/home"]["a"][0], 40);
        assert_eq!(raw["entries"][""]["/"][0], 100);

        let loaded = SizeCache::new(file);
        loaded.load();
        assert_eq!(loaded.get(Path::new("/home/a")).unwrap().bytes, 40);
        assert_eq!(loaded.get(Path::new("/")).unwrap().bytes, 100);
        assert!(loaded.get(Path::new("/home/old")).is_none());
        assert_eq!(loaded.children(Path::new("/home")).len(), 1);
    }

    #[test]
    fn reads_the_web_versions_float_timestamps() {
        let dir = tempfile::tempdir().unwrap();
        let file = dir.path().join("sizes.json");
        let at = (now() - 60.0).floor() + 0.5;
        std::fs::write(&file, format!(r#"{{"version":1,"entries":{{"/":{{"usr":[123,{at}]}},"/x":{{"bad":[1]}}}}}}"#)).unwrap();
        let cache = SizeCache::new(file);
        cache.load();
        assert_eq!(cache.get(Path::new("/usr")), Some(Remembered { bytes: 123, at }));
        assert!(cache.get(Path::new("/x/bad")).is_none());
    }

    #[test]
    fn adjusts_ancestor_totals() {
        let cache = SizeCache::new("/nonexistent".into());
        cache.put(Path::new("/"), 1000, 1.0);
        cache.put(Path::new("/home"), 500, 1.0);
        cache.put(Path::new("/home/a"), 100, 1.0);
        cache.adjust_ancestors(Path::new("/home/a"), -150);
        assert_eq!(cache.get(Path::new("/home")).unwrap().bytes, 350);
        assert_eq!(cache.get(Path::new("/")).unwrap().bytes, 850);
        assert_eq!(cache.get(Path::new("/home/a")).unwrap().bytes, 100);
    }
}

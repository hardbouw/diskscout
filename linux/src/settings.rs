use std::path::PathBuf;

use serde_json::{json, Value};

use crate::cache::write_atomically;
use crate::fsutil::xdg_dir;

pub const MAX_DEPTH: usize = 6;
pub const DEFAULT_DEPTH: usize = 3;

/// The few choices the app remembers, in `$XDG_CONFIG_HOME/diskscout/settings.json`.
#[derive(Debug, Clone, PartialEq)]
pub struct Settings {
    pub auto_calculate: bool,
    pub depth: usize,
    pub last_path: Option<PathBuf>,
}

impl Default for Settings {
    fn default() -> Self {
        Self { auto_calculate: true, depth: DEFAULT_DEPTH, last_path: None }
    }
}

impl Settings {
    pub fn default_file() -> PathBuf {
        xdg_dir("XDG_CONFIG_HOME", ".config").join("diskscout").join("settings.json")
    }

    pub fn load_from(file: &std::path::Path) -> Self {
        let mut settings = Self::default();
        let Some(json) = std::fs::read(file).ok().and_then(|raw| serde_json::from_slice::<Value>(&raw).ok()) else {
            return settings;
        };
        if let Some(auto) = json.get("autoCalculate").and_then(Value::as_bool) {
            settings.auto_calculate = auto;
        }
        if let Some(depth) = json.get("depth").and_then(Value::as_u64).filter(|d| (1..=MAX_DEPTH as u64).contains(d)) {
            settings.depth = depth as usize;
        }
        settings.last_path = json.get("lastPath").and_then(Value::as_str).map(PathBuf::from);
        settings
    }

    pub fn save_to(&self, file: &std::path::Path) {
        let payload = json!({
            "autoCalculate": self.auto_calculate,
            "depth": self.depth,
            "lastPath": self.last_path.as_ref().map(|p| p.to_string_lossy()),
        });
        if let Err(error) = write_atomically(file, payload.to_string().as_bytes()) {
            eprintln!("Disk Scout couldn't save its settings: {error}");
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn round_trips_and_ignores_bad_values() {
        let dir = tempfile::tempdir().unwrap();
        let file = dir.path().join("settings.json");
        assert_eq!(Settings::load_from(&file), Settings::default());
        let saved = Settings { auto_calculate: false, depth: 5, last_path: Some("/usr".into()) };
        saved.save_to(&file);
        assert_eq!(Settings::load_from(&file), saved);
        std::fs::write(&file, r#"{"depth": 40, "autoCalculate": "yes"}"#).unwrap();
        assert_eq!(Settings::load_from(&file), Settings::default());
    }
}

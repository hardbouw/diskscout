/// Decimal units with one decimal place, as `g_format_size` and GNOME Files show them.
pub fn format_bytes(bytes: i64) -> String {
    let bytes = bytes.max(0) as f64;
    if bytes < 1000.0 {
        return if bytes == 1.0 { "1 byte".into() } else { format!("{bytes} bytes") };
    }
    let mut value = bytes / 1000.0;
    for unit in ["kB", "MB", "GB", "TB", "PB"] {
        // Round first so 999.95 kB shows as 1.0 MB, not 1000.0 kB.
        if (value * 10.0).round() / 10.0 < 1000.0 {
            return format!("{value:.1} {unit}");
        }
        value /= 1000.0;
    }
    format!("{value:.1} EB")
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn matches_gnome_files() {
        assert_eq!(format_bytes(0), "0 bytes");
        assert_eq!(format_bytes(1), "1 byte");
        assert_eq!(format_bytes(999), "999 bytes");
        assert_eq!(format_bytes(1000), "1.0 kB");
        assert_eq!(format_bytes(4096), "4.1 kB");
        assert_eq!(format_bytes(999_950), "1.0 MB");
        assert_eq!(format_bytes(12_345_678_901), "12.3 GB");
    }
}

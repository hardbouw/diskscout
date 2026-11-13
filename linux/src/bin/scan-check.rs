//! Calculates one folder's size the way the app does and prints the result, for checking
//! against `du`. Uses a throwaway cache, so the app's remembered sizes aren't touched.
//!
//!     cargo run --release --bin scan-check -- ~

use std::path::PathBuf;
use std::time::Instant;

use diskscout::cache::SizeCache;
use diskscout::mounts::MountTable;
use diskscout::scan::ScanJob;

fn main() {
    let Some(path) = std::env::args_os().nth(1).map(PathBuf::from) else {
        eprintln!("usage: scan-check <folder>");
        std::process::exit(2);
    };
    let path = std::fs::canonicalize(&path).unwrap_or(path);
    let scratch = std::env::temp_dir().join(format!("diskscout-scan-check-{}.json", std::process::id()));
    let cache = SizeCache::new(scratch.clone());
    let mounts = MountTable::load().ok();
    let started = Instant::now();
    let job = ScanJob::new(path.clone(), 1, true);
    job.run(&cache, mounts.as_ref());
    let _ = std::fs::remove_file(&scratch);
    let snapshot = job.snapshot();
    let total = cache.get(&path).map(|r| r.bytes);
    println!("path      {}", path.display());
    println!("status    {:?}", snapshot.status);
    println!("bytes     {}", total.map_or("-".into(), |b| b.to_string()));
    println!("size      {}", total.map_or("-".into(), diskscout::format::format_bytes));
    println!("items     {}", snapshot.scanned);
    println!("unread    {}", snapshot.errors);
    println!("time      {:.1} s", started.elapsed().as_secs_f64());
}

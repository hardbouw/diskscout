//! The parts of Disk Scout that don't need GTK: walking folders, remembering sizes,
//! deciding which mounts to cross, and the wording shown in the window.

// stat field types differ between architectures, so the casts on them stay.
#![allow(clippy::unnecessary_cast)]

pub mod cache;
pub mod format;
pub mod fsutil;
pub mod listing;
pub mod mounts;
pub mod scan;
pub mod settings;
pub mod status;

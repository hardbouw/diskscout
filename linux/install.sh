#!/usr/bin/env bash
# Builds Disk Scout and installs it for the current user under ~/.local, so it shows up in the
# app grid. No administrator access needed. Run it again after changing the sources.
set -euo pipefail

APP_ID=za.co.hbit.DiskScout
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
prefix="${1:-$HOME/.local}"
data="${XDG_DATA_HOME:-$HOME/.local/share}"
[ "$prefix" != "$HOME/.local" ] && data="$prefix/share"

cargo build --release --manifest-path "$here/Cargo.toml" --bin diskscout

install -Dm755 "$here/target/release/diskscout" "$prefix/bin/diskscout"
# Point the launcher at the installed binary, since ~/.local/bin may not be on the desktop's PATH.
sed "s|^Exec=diskscout|Exec=$prefix/bin/diskscout|" "$here/data/$APP_ID.desktop" \
    | install -Dm644 /dev/stdin "$data/applications/$APP_ID.desktop"
install -Dm644 "$here/data/$APP_ID.metainfo.xml" "$data/metainfo/$APP_ID.metainfo.xml"
install -Dm644 "$here/data/icons/$APP_ID.svg" "$data/icons/hicolor/scalable/apps/$APP_ID.svg"
install -Dm644 "$here/data/icons/$APP_ID-symbolic.svg" "$data/icons/hicolor/symbolic/apps/$APP_ID-symbolic.svg"

command -v update-desktop-database >/dev/null && update-desktop-database -q "$data/applications" || true
command -v gtk-update-icon-cache >/dev/null && gtk-update-icon-cache -qtf "$data/icons/hicolor" 2>/dev/null || true

echo "Installed Disk Scout in $prefix/bin/diskscout. Open it from the app grid, or run diskscout."

#!/usr/bin/env bash
# Removes what install.sh put under ~/.local. Remembered sizes (~/.cache/diskscout) and
# settings (~/.config/diskscout) stay; delete those folders too for a clean slate.
set -euo pipefail

APP_ID=za.co.hbit.DiskScout
prefix="${1:-$HOME/.local}"
data="${XDG_DATA_HOME:-$HOME/.local/share}"
[ "$prefix" != "$HOME/.local" ] && data="$prefix/share"

rm -f "$prefix/bin/diskscout" \
      "$data/applications/$APP_ID.desktop" \
      "$data/metainfo/$APP_ID.metainfo.xml" \
      "$data/icons/hicolor/scalable/apps/$APP_ID.svg" \
      "$data/icons/hicolor/symbolic/apps/$APP_ID-symbolic.svg"

command -v update-desktop-database >/dev/null && update-desktop-database -q "$data/applications" || true
command -v gtk-update-icon-cache >/dev/null && gtk-update-icon-cache -qtf "$data/icons/hicolor" 2>/dev/null || true

echo "Removed Disk Scout from $prefix."

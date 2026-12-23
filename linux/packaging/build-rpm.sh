#!/usr/bin/env bash
# Tests Disk Scout for Linux and builds its Fedora RPM (x86_64) into releases/linux/.
# Run it on Fedora, or from the Mac in the fedora-builder:45 container (hardbouw/buildhost):
#
#   fbuild "<path to this repo>" linux/packaging/build-rpm.sh
#
#   -> releases/linux/diskscout-<version>-<release>.fc45.x86_64.rpm, <release> = the commit count
set -euo pipefail
LINUX_DIR="$(cd "$(dirname "$0")/.." && pwd)"
cd "$LINUX_DIR"
die() { echo "build-rpm: $*" >&2; exit 1; }
[ "$(uname -s)-$(uname -m)" = Linux-x86_64 ] || die "build on x86_64 Linux (from a Mac: fbuild <repo> linux/packaging/build-rpm.sh)"
for tool in cargo rpmbuild desktop-file-validate; do command -v "$tool" >/dev/null || die "$tool is missing"; done

ID=za.co.hbit.DiskScout
VERSION="$(sed -n 's/^version = "\(.*\)"/\1/p' Cargo.toml | head -1)"
RELEASE=$(git rev-list --count HEAD 2>/dev/null) || die "no git history here; build from a clone"
TARGET="${CARGO_TARGET_DIR:-$LINUX_DIR/target}"
cargo test --locked --quiet --target-dir "$TARGET"
cargo build --release --locked --bin diskscout --target-dir "$TARGET"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
stage="$work/stage"
install -Dm755 "$TARGET/release/diskscout" "$stage/usr/bin/diskscout"
strip --strip-unneeded "$stage/usr/bin/diskscout"
install -Dm644 "data/$ID.desktop" "$stage/usr/share/applications/$ID.desktop"
install -Dm644 "data/$ID.metainfo.xml" "$stage/usr/share/metainfo/$ID.metainfo.xml"
install -Dm644 "data/icons/$ID.svg" "$stage/usr/share/icons/hicolor/scalable/apps/$ID.svg"
install -Dm644 "data/icons/$ID-symbolic.svg" "$stage/usr/share/icons/hicolor/symbolic/apps/$ID-symbolic.svg"
desktop-file-validate "$stage/usr/share/applications/$ID.desktop"

rpmbuild --quiet -bb packaging/rpm/diskscout.spec --define "_topdir $work/rpm" \
  --define "ds_stage $stage" --define "ds_version $VERSION" --define "ds_release $RELEASE"
out="$LINUX_DIR/../releases/linux"
mkdir -p "$out"
rm -f "$out"/diskscout-*.rpm
cp "$work"/rpm/RPMS/x86_64/*.rpm "$out/"
[ -z "${FBUILD_OUT:-}" ] || cp "$work"/rpm/RPMS/x86_64/*.rpm "$FBUILD_OUT/"
ls -l "$out"

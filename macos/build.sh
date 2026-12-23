#!/bin/bash
# Builds the native Disk Scout.app with the Swift compiler from Xcode / Command Line Tools.
# Usage: macos/build.sh [destination folder]   (default: ~/Applications)
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
DEST_DIR="${1:-$HOME/Applications}"
BUILD="$HERE/build"
APP="$BUILD/Disk Scout.app"

rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"

echo "Compiling…"
xcrun swiftc \
  -O \
  -swift-version 5 \
  -parse-as-library \
  -target "$(uname -m)-apple-macos14.0" \
  -module-name DiskScout \
  "$HERE"/Sources/*.swift \
  "$HERE"/Sources/About/*.swift \
  -o "$APP/Contents/MacOS/DiskScout"

cat > "$APP/Contents/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleName</key><string>Disk Scout</string>
  <key>CFBundleDisplayName</key><string>Disk Scout</string>
  <key>CFBundleIdentifier</key><string>local.diskscout</string>
  <key>CFBundleVersion</key><string>3.0.1</string>
  <key>CFBundleShortVersionString</key><string>3.0.1</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleExecutable</key><string>DiskScout</string>
  <key>CFBundleIconFile</key><string>AppIcon</string>
  <key>LSMinimumSystemVersion</key><string>14.0</string>
  <key>LSApplicationCategoryType</key><string>public.app-category.utilities</string>
  <key>NSHighResolutionCapable</key><true/>
  <key>NSHumanReadableCopyright</key><string>Disk usage explorer and dual-pane file manager.</string>
</dict>
</plist>
PLIST

# Icon: render the SVG with Quick Look, then build an .icns.
ICON_WORK="$(mktemp -d)"
trap 'rm -rf "$ICON_WORK"' EXIT
if /usr/bin/qlmanage -t -s 1024 -o "$ICON_WORK" "$HERE/AppIcon.svg" >/dev/null 2>&1 \
  && [ -f "$ICON_WORK/AppIcon.svg.png" ]; then
  ICONSET="$ICON_WORK/AppIcon.iconset"
  mkdir -p "$ICONSET"
  for size in 16 32 128 256 512; do
    sips -z "$size" "$size" "$ICON_WORK/AppIcon.svg.png" --out "$ICONSET/icon_${size}x${size}.png" >/dev/null
    sips -z $((size * 2)) $((size * 2)) "$ICON_WORK/AppIcon.svg.png" --out "$ICONSET/icon_${size}x${size}@2x.png" >/dev/null
  done
  iconutil -c icns "$ICONSET" -o "$APP/Contents/Resources/AppIcon.icns"
else
  echo "Note: couldn't render the icon; the app will use the default icon."
fi

# Sign with your own certificate when one is available: a stable signature lets
# macOS remember folder and Full Disk Access permissions across rebuilds.
# Override with SIGN_IDENTITY="…" (use "-" for an ad-hoc signature).
if [ -z "${SIGN_IDENTITY:-}" ]; then
  IDENTITIES="$(security find-identity -v -p codesigning 2>/dev/null || true)"
  for kind in "Developer ID Application" "Apple Development"; do
    SIGN_IDENTITY="$(printf '%s\n' "$IDENTITIES" | awk -v kind="$kind" 'index($0, "\"" kind) { print $2; exit }')"
    [ -n "$SIGN_IDENTITY" ] && break
  done
  SIGN_IDENTITY="${SIGN_IDENTITY:--}"
fi
if [ "$SIGN_IDENTITY" = "-" ]; then
  echo "Signing ad hoc (no developer certificate found)."
  codesign --force --sign - "$APP"
else
  echo "Signing with $(security find-identity -v -p codesigning | awk -v id="$SIGN_IDENTITY" '$2 == id { $1 = ""; $2 = ""; print; exit }' | sed 's/^ *//')"
  codesign --force --options runtime --sign "$SIGN_IDENTITY" "$APP"
fi
codesign --verify --strict "$APP"

mkdir -p "$DEST_DIR"
rm -rf "$DEST_DIR/Disk Scout.app"
ditto "$APP" "$DEST_DIR/Disk Scout.app"
echo "Installed $DEST_DIR/Disk Scout.app"

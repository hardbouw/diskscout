#!/usr/bin/env bash
# Builds the Flatpak, installs it for the current user, and writes a single-file bundle
# (flatpak/diskscout.flatpak) that installs on any distro with Flatpak and Flathub.
#
# Needs flatpak-builder, plus the GNOME 50 SDK and Rust extension from Flathub:
#   flatpak install --user flathub org.gnome.Platform//50 org.gnome.Sdk//50 \
#       org.freedesktop.Sdk.Extension.rust-stable//25.08
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$here"
flatpak-builder --user --force-clean --install --repo=repo --state-dir=.flatpak-builder \
    build-dir za.co.hbit.DiskScout.yml
flatpak build-bundle --runtime-repo=https://dl.flathub.org/repo/flathub.flatpakrepo \
    repo diskscout.flatpak za.co.hbit.DiskScout
echo "Installed. Run it with: flatpak run za.co.hbit.DiskScout"
echo "Bundle for other machines: $here/diskscout.flatpak"

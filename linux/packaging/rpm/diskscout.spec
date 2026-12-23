# Disk Scout for Fedora (x86_64). Built by linux/packaging/build-rpm.sh from a staged install tree.
%global debug_package %{nil}
%global _build_id_links none

Name:           diskscout
Version:        %{ds_version}
Release:        %{ds_release}%{?dist}
Summary:        Find the large files and folders using your disk space
License:        LicenseRef-Proprietary
URL:            https://github.com/hardbouw/diskscout
ExclusiveArch:  x86_64
# GTK 4 and libadwaita come from the binary's own library requirements (rpm finds them).

%description
Disk Scout is a small, read-only browser for finding large files and folders. It calculates
folder sizes in the background and remembers them. It never deletes, moves or uploads anything.

%install
cp -a %{ds_stage}/. %{buildroot}/

%files
%{_bindir}/diskscout
%{_datadir}/applications/za.co.hbit.DiskScout.desktop
%{_datadir}/icons/hicolor/scalable/apps/za.co.hbit.DiskScout.svg
%{_datadir}/icons/hicolor/symbolic/apps/za.co.hbit.DiskScout-symbolic.svg
%{_datadir}/metainfo/za.co.hbit.DiskScout.metainfo.xml

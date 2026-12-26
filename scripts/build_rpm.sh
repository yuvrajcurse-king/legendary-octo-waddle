#!/usr/bin/env bash
# Repackages the binary from scripts/build_deb.sh as an RPM. Needs: rpm (rpmbuild), dpkg-deb.
set -euo pipefail
cd "$(dirname "$0")/.."
V=$(grep -oP 'project\(QUADREST VERSION \K[0-9.]+' CMakeLists.txt); T=$(mktemp -d)
dpkg-deb -x dist/quadrest_${V}_amd64.deb "$T/root"
cat > "$T/q.spec" <<SPEC
Name: quadrest
Version: $V
Release: 1
Summary: QUADREST system monitor
License: Proprietary
%global __os_install_post %{nil}
%description
QUADREST system monitor for Linux.
%install
cp -a $T/root/. %{buildroot}/
%files
/usr/bin/quadrest
/usr/share/applications/quadrest.desktop
SPEC
rpmbuild -bb --target x86_64 --define "_topdir $T/rpm" "$T/q.spec" >/dev/null
cp "$T"/rpm/RPMS/*/*.rpm dist/; rm -rf "$T"

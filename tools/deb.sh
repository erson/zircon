#!/bin/sh
set -eu
version=${1:?supply package version}
dpkg --validate-version "$version"
make
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
mkdir -p "$stage/DEBIAN" "$stage/usr/share/zircon"
install -Dm755 bin/zircon "$stage/usr/bin/zircon"
cp -R www "$stage/usr/share/zircon/"
cat > "$stage/DEBIAN/control" <<CONTROL
Package: zircon
Version: $version
Architecture: $(dpkg --print-architecture)
Maintainer: Zircon contributors <erson@users.noreply.github.com>
Depends: libc6 (>= 2.34)
Description: Experimental static HTTP server
CONTROL
dpkg-deb --root-owner-group --build "$stage" bin/zircon.deb

#!/bin/sh
set -eu
version=${1:?supply package version}
dpkg --validate-version "$version"
make completions
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
mkdir -p "$stage/DEBIAN" "$stage/usr/share/zircon"
install -Dm755 bin/zircon "$stage/usr/bin/zircon"
cp -R bin/zircon-tools "$stage/usr/bin/"
cp -R www "$stage/usr/share/zircon/"
install -Dm644 conf/production.conf "$stage/etc/zircon/production.conf"
echo /etc/zircon/production.conf > "$stage/DEBIAN/conffiles"
for unit in zircon.service zircon.socket; do
    install -Dm644 "conf/$unit" "$stage/usr/lib/systemd/system/$unit"
done
install -Dm644 bin/completions/zircon.bash "$stage/usr/share/bash-completion/completions/zircon"
install -Dm644 bin/completions/_zircon "$stage/usr/share/zsh/vendor-completions/_zircon"
install -Dm644 bin/completions/zircon.fish "$stage/usr/share/fish/vendor_completions.d/zircon.fish"
mkdir "$stage/debian"
printf 'Source: zircon\nSection: web\nPriority: optional\n' > "$stage/debian/control"
depends=$(cd "$stage" && dpkg-shlibdeps -O usr/bin/zircon)
depends=${depends#shlibs:Depends=}
test -n "$depends"
rm "$stage/debian/control"
rmdir "$stage/debian"
cat > "$stage/DEBIAN/control" <<CONTROL
Package: zircon
Version: $version
Architecture: $(dpkg --print-architecture)
Maintainer: Zircon contributors <erson@users.noreply.github.com>
Depends: $depends
Suggests: python3 (>= 3.10), qrencode, gcc, libc6-dev, zlib1g-dev
Description: Experimental static HTTP server
CONTROL
dpkg-deb --root-owner-group --build "$stage" bin/zircon.deb

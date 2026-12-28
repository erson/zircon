#!/bin/sh
# Create a flat repository for a dedicated HTTPS directory. Never upload it.
set -eu
key=${1:?usage: tools/apt-repo.sh SIGNING_KEY_FINGERPRINT}
out="artifacts/v$(cut -d'"' -f2 include/version.h)"
cd "$out"
sha256sum -c SHA256SUMS
mkdir apt
cp ./*-linux-*.deb apt/
cd apt
gpg --batch --export "$key" >zircon.gpg
test -s zircon.gpg
apt-ftparchive packages . >Packages
test "$(grep -c '^Package: zircon$' Packages)" = 2
gzip -kn Packages
apt-ftparchive release . >../Release
mv ../Release .
gpg --batch --local-user "$key" --clearsign -o InRelease Release
gpgv --keyring "$PWD/zircon.gpg" InRelease

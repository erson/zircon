#!/bin/sh
# Run from a clean, trusted Zircon checkout inside the build container.
set -eu
revision=${1:?specify the full source commit}
make strict
bin/zircon --platform-info
make test
make sanitize
tools/package.sh "$revision"
for sum in artifacts/v*/*-linux-x64.*.sha256; do
    sha256sum -c "$sum"
    # Keep checksums usable after the artifact leaves the build container.
    sed -i 's|  .*/|  |' "$sum"
    (cd "$(dirname "$sum")" && sha256sum -c "$(basename "$sum")")
done

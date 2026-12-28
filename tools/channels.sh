#!/bin/sh
# Stage only. Run after tools/release.sh from the same revision.
set -eu
cd "$(dirname "$0")/.."
version=$(cut -d'"' -f2 include/version.h)
out="$PWD/artifacts/v$version"
(cd "$out"; if command -v sha256sum >/dev/null; then sha256sum -c SHA256SUMS; else shasum -a 256 -c SHA256SUMS; fi)
mkdir -p "$out/tap/Formula" "$out/aur"
cp "$out/zircon.rb" "$out/tap/Formula/"
sha=$(awk '/linux-x64.tar.gz$/ {print $1}' "$out/SHA256SUMS")
test "${#sha}" = 64
sed "s/@VERSION@/$version/g;s/@SHA@/$sha/g" integrations/arch/PKGBUILD.in > "$out/aur/PKGBUILD"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cp integrations/npm/zircon.js LICENSE "$tmp"
for arch in macos-arm64 linux-arm64 linux-x64; do
    mkdir "$tmp/$arch"
    tar xzf "$out/zircon-v$version-$arch.tar.gz" -C "$tmp/$arch" zircon zircon-tools
done
cat > "$tmp/package.json" <<JSON
{
  "name": "@erson/zircon", "version": "$version", "license": "MIT",
  "description": "Preview, inspect and package websites from your terminal",
  "repository": "github:erson/zircon", "bin": {"zircon": "zircon.js"},
  "os": ["darwin","linux"], "cpu": ["arm64","x64"], "engines": {"node": ">=18"}
}
JSON
cat > "$tmp/README.md" <<'INFO'
# Zircon

Use `npx @erson/zircon --help`. Includes macOS arm64 and glibc Linux arm64/x64
binaries. Site commands use Python 3.10+. Pack needs cc and zlib headers.
See https://github.com/erson/zircon for examples and the MCP guide.
INFO
(cd "$tmp"; npm pack --ignore-scripts --pack-destination "$out")
npx --offline --yes --package "$out/erson-zircon-$version.tgz" zircon doctor examples/dist --strict

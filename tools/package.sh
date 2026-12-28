#!/bin/sh
# Run in a clean native checkout or a container populated by git archive.
set -eu
version=v$(awk -F'"' '/^#define ZIRCON_VERSION/ {print $2}' include/version.h)
rev=${1:-$(git rev-parse HEAD)}
case $(uname -s)-$(uname -m) in
    Darwin-arm64) target=macos-arm64 ;;
    Linux-aarch64) target=linux-arm64 ;;
    Linux-x86_64) target=linux-x64 ;;
    *) echo "Unsupported release target" >&2; exit 1 ;;
esac
make strict
make completions
out="$PWD/artifacts/$version"
mkdir -p "$out"
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
cp -R bin/zircon bin/zircon-tools bin/completions LICENSE "$stage/"
printf '%s\n' "$rev" >"$stage/REVISION"
archive="$out/zircon-$version-$target.tar.gz"
COPYFILE_DISABLE=1 tar czf "$archive" -C "$stage" zircon zircon-tools completions LICENSE REVISION
mkdir "$stage/unpacked"
tar xzf "$archive" -C "$stage/unpacked"
app="$stage/unpacked/zircon"
[ "$("$app" --version)" = "zircon ${version#v}" ]
"$app" check --root docs/site
"$app" doctor docs/site --json
"$app" pack docs/site -o "$stage/preview"
"$stage/preview" --version
if [ "$(uname -s)" = Linux ]; then
    tools/deb.sh "${version#v}"
    dpkg-deb -x bin/zircon.deb "$stage/debian"
    "$stage/debian/usr/bin/zircon" agent --check docs/site
    cp bin/zircon.deb "$out/zircon-$version-$target.deb"
    for file in "$archive" "$out/zircon-$version-$target.deb"; do
        sha256sum "$file" > "$file.sha256"
    done
fi

#!/bin/sh
# Run as a single compound command so a truncated download cannot begin installing.
(
set -eu
die() { printf 'zircon: %s\n' "$*" >&2; exit 1; }
version=${ZIRCON_VERSION:-v1.2.1}
case "$version" in *[!v0-9.]*) die "invalid release version" ;; esac
printf '%s\n' "$version" | grep -Eq '^v[0-9]+\.[0-9]+\.[0-9]+$' || die "expected vMAJOR.MINOR.PATCH"
case "$(uname -s)-$(uname -m)" in
    Darwin-arm64) target=macos-arm64 ;;
    Linux-aarch64|Linux-arm64) target=linux-arm64 ;;
    Linux-x86_64) target=linux-x64 ;;
    *) die "no binary for this system. Build from https://github.com/erson/zircon" ;;
esac
prefix=${ZIRCON_PREFIX:-"$HOME/.local"}
case "$prefix" in /*) ;; *) die "ZIRCON_PREFIX must be absolute" ;; esac
dest="$prefix/lib/zircon/$version-$target"
link="$prefix/bin/zircon"
if [ -L "$link" ]; then
    case "$(readlink "$link")" in "$prefix"/lib/zircon/v*/zircon) ;; *) die "refusing to replace $link" ;; esac
elif [ -e "$link" ]; then
    die "refusing to replace $link"
fi
base=${ZIRCON_RELEASE_URL:-"https://github.com/erson/zircon/releases/download/$version"}
case "$base" in https://*|http://127.0.0.1:*) ;; *) die "use HTTPS or a loopback test mirror" ;; esac
name="zircon-$version-$target.tar.gz"
mkdir -p "$prefix/bin" "$prefix/lib/zircon"
tmp=$(mktemp -d "$prefix/lib/zircon/.install.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
for file in SHA256SUMS "$name"; do
    curl --proto-redir '=https' -fsSL --retry 2 "$base/$file" -o "$file" || die "cannot download $file for $version"
done
expected=$(awk -v file="$name" '$2 == file {print $1}' SHA256SUMS)
if command -v sha256sum >/dev/null; then
    actual=$(sha256sum "$name")
else
    actual=$(shasum -a 256 "$name")
fi
[ "$expected" = "${actual%% *}" ] || die "checksum mismatch for $name"
mkdir app
tar -xzf "$name" -C app
[ "$(app/zircon --version)" = "zircon ${version#v}" ] || die "binary does not match release or platform"
if [ -e "$dest" ] || [ -L "$dest" ]; then
    if [ -L "$dest" ] || ! diff -qr app "$dest" >/dev/null; then
        die "different files already exist in $dest"
    fi
else
    mv app "$dest"
fi
ln -s "$dest/zircon" current
mv -f current "$link"
printf 'Installed %s at %s\n' "$version" "$link"
case ":$PATH:" in *":$prefix/bin:"*) ;; *) printf 'Add %s/bin to PATH.\n' "$prefix" ;; esac
printf '%s\n' 'Try zircon --help. Tools need Python 3.10+. Pack also needs cc and zlib headers.'
)

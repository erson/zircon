#!/bin/sh
# Local and manual. Never publish a release, push a tag or modify a tap.
set -eu
cd "$(dirname "$0")/.."
version=${1:?usage: tools/release.sh vMAJOR.MINOR.PATCH}
die() { echo "$*" >&2; exit 1; }
printf '%s\n' "$version" | grep -Eq '^v(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)$' || die 'Expected vMAJOR.MINOR.PATCH'
[ "$version" = "v$(cut -d'"' -f2 include/version.h)" ] || die 'Update include/version.h first'
[ -z "$(git status --porcelain)" ] || die 'Commit changes before packaging'
python3 - "${version#v}" <<'PYTHON'
import json, pathlib, sys
v = sys.argv[1]
def read(name):
    return pathlib.Path(name).read_text()
versions = [json.loads(read('integrations/' + name))['version']
            for name in ('mcp/server.json', 'vscode/package.json')]
versions.extend(item['version'] for item in json.loads(read('integrations/mcp/server.json'))['packages'])
if (any(item != v for item in versions) or f'version = "{v}"' not in read('integrations/mcp/pyproject.toml')
        or f'version = "{v}"' not in read('flake.nix') or 'ZIRCON_VERSION:-v'+v+'}' not in read('install.sh')):
    sys.exit('Align installer, MCP, extension and flake versions with include/version.h')
PYTHON
rev=$(git rev-parse HEAD)
repo=erson/zircon
out="$PWD/artifacts/$version"
make strict
make test
make sanitize
tools/package.sh "$rev"
for arch in arm64 x64; do
    package="$out/zircon-$version-linux-$arch"
    if [ "${ZIRCON_BUILD_LINUX:-0}" = 1 ] || [ ! -f "$package.deb" ] ||
       [ "$(tar xOf "$package.tar.gz" REVISION 2>/dev/null || true)" != "$rev" ]; then
        command -v docker >/dev/null || die "Collect Linux packages for $rev or install Docker with amd64 and arm64 support"
        tools/linux-packages.sh
        break
    fi
done
set --
for target in macos-arm64 linux-arm64 linux-x64; do
    file="zircon-$version-$target"
    [ "$(tar xOf "$out/$file.tar.gz" REVISION)" = "$rev" ] ||
        die "Missing or stale $target package. Run tools/linux-packages.sh at $rev and collect artifacts/$version."
    set -- "$@" "$file.tar.gz"
    if [ "$target" != macos-arm64 ]; then
        test -s "$out/$file.deb" || die "Missing $file.deb"
        python3 - "$out/$file" <<'PYTHON'
from hashlib import sha256
from pathlib import Path
import sys
base = sys.argv[1]
for suffix in ('.deb', '.tar.gz'):
    name = Path(base + suffix)
    if sha256(name.read_bytes()).hexdigest() != Path(str(name) + '.sha256').read_text().split()[0]:
        sys.exit(f'Package changed after verification: {name}')
PYTHON
        set -- "$@" "$file.deb"
    fi
done
git archive --prefix="zircon-${version#v}/" --format=tar.gz -o "$out/zircon-$version-source.tar.gz" "$rev"
set -- "$@" "zircon-$version-source.tar.gz"
awk -v section="[${version#v}]" '/^## /{if(show)exit; show=($2==section); next} show' CHANGELOG.md > "$out/NOTES.md"
grep -q '^-' "$out/NOTES.md" || die "Add release notes under ## [${version#v}]"
cp install.sh "$out/"
set -- "$@" install.sh
(
    cd "$out"
    if command -v sha256sum >/dev/null; then
        sha256sum "$@" > SHA256SUMS
        sha256sum -c SHA256SUMS
    else
        shasum -a 256 "$@" > SHA256SUMS
        shasum -a 256 -c SHA256SUMS
    fi
)
python3 test/install.py "$out"
digest=$(awk '/-source.tar.gz$/ {print $1}' "$out/SHA256SUMS")
sed "/^  homepage /a\\
  url \"https://github.com/$repo/releases/download/$version/zircon-$version-source.tar.gz\"\\
  version \"${version#v}\"\\
  sha256 \"$digest\"
" Formula/zircon.rb > "$out/zircon.rb"
echo "Prepared $out for $rev"
if [ "${ZIRCON_DRY_RUN:-0}" = 1 ]; then exit 0; fi
[ "$(gh api "repos/$repo/commits/$rev" --jq .sha)" = "$rev" ] || die 'Push this commit to a branch first'
if git rev-parse --verify -q "refs/tags/$version" >/dev/null; then
    [ "$(git rev-list -1 "$version")" = "$rev" ] || die 'Tag points elsewhere'
fi
remote=$(git ls-remote --tags origin "refs/tags/$version")
[ -z "$remote" ] || die "Remote tag $version already exists"
codename=$(awk -F ' *[|] *' -v tag="$version" '$2 == tag {print $3; exit}' docs/release.md)
title="Zircon $version"
if [ -n "$codename" ]; then title="$title — $codename"; fi
cd "$out"
gh release create "$version" "$@" SHA256SUMS --repo "$repo" --draft --target "$rev" \
    --title "$title" --notes-file NOTES.md

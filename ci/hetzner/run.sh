#!/bin/bash
set -euo pipefail
umask 077
cd "$(dirname "$0")"
exec 9>lock
flock -n 9 || exit 0
export GIT_TERMINAL_PROMPT=0
engine=(docker --context rootless)
[[ $("${engine[@]}" info --format '{{json .SecurityOptions}}') == *rootless* ]]
image=$("${engine[@]}" image inspect erson-zircon-ci:local --format '{{.Id}}')
mkdir -p packages
find packages -mindepth 1 -maxdepth 1 -type d -name 'build-*' -mmin +10080 -exec rm -rf -- {} +
if [[ ! -d source.git ]]; then git init --bare -q source.git; fi
git --git-dir=source.git fetch --quiet --depth=1 --no-tags https://github.com/erson/zircon.git refs/heads/main
rev=$(git --git-dir=source.git rev-parse FETCH_HEAD)
key="$rev:$image"
if [[ ${1:-} != --force && -f passed && $(cat passed) == "$key" ]]; then
    echo "Already tested $rev"
    exit 0
fi
echo "Testing $rev on $image"
stage=$(mktemp -d .stage.XXXXXXXX)
container=
cleanup() {
    if [[ -n $container ]]; then "${engine[@]}" rm -f "$container" >/dev/null || true; fi
    rm -rf -- "$stage"
}
trap cleanup EXIT
container=$("${engine[@]}" create -i --name erson-zircon-ci-check --label ci.repository=erson/zircon-ci \
    --init --network none --cap-drop ALL --security-opt no-new-privileges \
    --cpus 4 --memory 4g --pids-limit 512 --log-driver none "$image" "$rev")
git --git-dir=source.git archive "$rev" | "${engine[@]}" start -ai "$container"
[[ $("${engine[@]}" inspect --format '{{.State.ExitCode}}' "$container") == 0 ]]
"${engine[@]}" cp "$container:/home/builder/source/artifacts/." "$stage/"
(
    cd "$stage"
    shopt -s nullglob
    files=(v*/zircon-v*-linux-x64.deb v*/zircon-v*-linux-x64.tar.gz)
    [[ ${#files[@]} == 2 ]]
    for file in "${files[@]}"; do
        [[ -f $file && ! -L $file && -f $file.sha256 && ! -L $file.sha256 ]]
        (cd "$(dirname "$file")" && sha256sum -c "$(basename "$file").sha256")
    done
    [[ $(tar xOf "${files[1]}" REVISION) == "$rev" ]]
)
dest="packages/build-$(date -u +%Y%m%dT%H%M%SZ)-$rev"
touch "$stage"
mv -T "$stage" "$dest"
echo "$key" >passed
echo "Verified $dest"

#!/bin/sh
# Docker must be able to run both platforms (Docker Desktop or binfmt).
set -eu
rev=$(git rev-parse HEAD)
mkdir -p artifacts
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
git archive "$rev" > "$tmp/tree.tar"
for arch in arm64 amd64; do
    docker build --platform "linux/$arch" -t "zircon-build:$arch" - <<'BUILD'
FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends build-essential python3 zlib1g-dev curl ca-certificates git
BUILD
    docker run --platform "linux/$arch" --rm -i -v "$PWD/artifacts:/src/artifacts" -w /src \
        "zircon-build:$arch" sh -ec 'tar xf -; tools/package.sh "$1"' sh "$rev" < "$tmp/tree.tar"
done

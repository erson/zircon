#!/bin/sh
# Build the cross-linker locally. No site content in the image.
set -eu
cd "$(dirname "$0")/.."
version=$(cut -d'"' -f2 include/version.h)
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
cp -R Makefile src include tools/packed.c "$stage/"
cat > "$stage/Dockerfile" <<'BUILD'
FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends build-essential zlib1g-dev
WORKDIR /build
COPY . .
RUN make bin/zircon-tools/libzircon.a
USER 65534
WORKDIR /tmp
ENTRYPOINT ["sh","-ec","tar xf - && cc -O2 /build/packed.c -I. /build/bin/zircon-tools/libzircon.a -lpthread -lz -o app && ./app --verify >&2 && cat app"]
BUILD
docker build --platform linux/amd64 -t "zircon-pack:$version" "$stage"

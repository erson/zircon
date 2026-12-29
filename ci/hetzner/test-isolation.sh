#!/bin/bash
# Exercise the real container settings without registering with GitHub.
set -euo pipefail
host=${1:?specify the SSH target}
start=$(dirname "$0")/start.sh
remote() { ssh -o BatchMode=yes "$host" "$@"; }
ids=$(remote 'sh -s' < "$start")
read -r c n <<< "$ids"
[[ $c =~ ^[a-f0-9]{64}$ && $n =~ ^[a-f0-9]{64}$ ]]
trap 'remote "docker rm -f $c && docker network rm $n" </dev/null' EXIT
remote "docker inspect $c" </dev/null | python3 -c '
import json, sys
x = json.load(sys.stdin)[0]
h = x["HostConfig"]
assert not x["Mounts"] and not h["PortBindings"] and not h["Privileged"]
assert x["Config"]["User"] == "runner" and h["CapDrop"] == ["ALL"]
assert h["NanoCpus"] == 4000000000 and h["Memory"] == 4294967296 and h["PidsLimit"] == 512
assert list(x["NetworkSettings"]["Networks"]) == ["erson-zircon-ci"]
assert x["Config"]["Labels"]["ci.repository"] == "erson/zircon-ci"
'
if reason=$(remote 'sh -s' < "$start" 2>&1); then
    echo 'Duplicate start unexpectedly succeeded' >&2
    exit 1
fi
[[ $reason == *'Refusing to reuse it.'* ]]
remote "docker exec $c sh -ec 'test ! -S /var/run/docker.sock && test ! -e .registered && test ! -e .credentials && test -w .'" </dev/null
[[ $(remote "docker network inspect $n --format '{{len .Containers}}'" </dev/null) == 1 ]]
echo 'Isolation and duplicate start checks passed'

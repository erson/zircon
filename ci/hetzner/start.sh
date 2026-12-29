#!/bin/sh
# Run over SSH. Return only the IDs created by this invocation.
set -eu
docker info --format '{{json .SecurityOptions}}' | grep -q rootless
name=erson-zircon-ci
owner=ci.repository=erson/zircon-ci
if docker container inspect "$name" >/dev/null 2>&1 || docker network inspect "$name" >/dev/null 2>&1; then
    echo "Existing $name container or network. Refusing to reuse it." >&2
    exit 1
fi
image=$(docker image inspect zircon-ci:2.339.1 --format '{{.Id}}')
network=$(docker network create --driver bridge --label "$owner" "$name")
if ! container=$(docker run -d --init --name "$name" --label "$owner" --network "$network" \
    --restart unless-stopped --cap-drop ALL --security-opt no-new-privileges \
    --cpus 4 --memory 4g --pids-limit 512 \
    --log-driver local --log-opt max-size=10m --log-opt max-file=3 \
    --entrypoint sh "$image" -ec 'until test -f .registered; do sleep 2; done; exec ./run.sh'); then
    docker network rm "$network" >/dev/null
    exit 1
fi
printf '%s %s\n' "$container" "$network"

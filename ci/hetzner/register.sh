#!/bin/bash
# Run on the operator's computer. The host receives only a registration token.
set -euo pipefail
host=${1:?specify the SSH target}
repo=erson/zircon-ci
if [[ $(gh api "repos/$repo" --jq '.private and .permissions.admin') != true ]]; then
    echo "Require admin access to private $repo" >&2
    exit 1
fi
ssh -o BatchMode=yes "$host" 'set -eu
docker info --format "{{json .SecurityOptions}}" | grep -q rootless
docker run -d --init --name zircon-ci --restart unless-stopped \
    --cap-drop ALL --security-opt no-new-privileges --cpus 4 --memory 4g --pids-limit 512 \
    --log-driver local --log-opt max-size=10m --log-opt max-file=3 \
    --entrypoint sh zircon-ci:2.339.1 -ec "until test -f .registered; do sleep 2; done; exec ./run.sh"'
if ! gh api -X POST "repos/$repo/actions/runners/registration-token" --jq .token |
    ssh -o BatchMode=yes "$host" 'docker exec -i zircon-ci bash -ec '\''read -r ACTIONS_RUNNER_INPUT_TOKEN
        export ACTIONS_RUNNER_INPUT_TOKEN
        ./config.sh --unattended --url https://github.com/erson/zircon-ci \
            --name zircon-hetzner-x64 --labels zircon-hetzner --work _work
        touch .registered'\'''; then
    ssh -o BatchMode=yes "$host" 'docker rm -f zircon-ci'
    exit 1
fi

#!/bin/bash
# Run on the operator's computer. The host receives only a registration token.
set -euo pipefail
host=${1:?specify the SSH target}
repo=erson/zircon-ci
if [[ $(gh api "repos/$repo" --jq '.full_name == "erson/zircon-ci" and .private and .permissions.admin') != true ]]; then
    echo "Require admin access to private $repo" >&2
    exit 1
fi
ids=$(ssh -o BatchMode=yes "$host" 'sh -s' < "$(dirname "$0")/start.sh")
read -r container network <<< "$ids"
[[ $container =~ ^[a-f0-9]{64}$ && $network =~ ^[a-f0-9]{64}$ ]]
configure=$(cat <<'CONFIG'
read -r ACTIONS_RUNNER_INPUT_TOKEN
export ACTIONS_RUNNER_INPUT_TOKEN
./config.sh --unattended --url https://github.com/erson/zircon-ci \
    --name erson-zircon-ci-x64 --no-default-labels --labels erson-zircon-ci-hetzner-x64 --work _work
touch .registered
CONFIG
)
if ! gh api -X POST "repos/$repo/actions/runners/registration-token" --jq .token |
    ssh -o BatchMode=yes "$host" "docker exec -i $container bash -ec '$configure'"; then
    ssh -o BatchMode=yes "$host" "docker rm -f $container && docker network rm $network"
    exit 1
fi

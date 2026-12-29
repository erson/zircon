#!/bin/bash
# Run the committed source without GitHub credentials, network or host mounts.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
rev=$(git rev-parse HEAD)
script=$(base64 < ci/hetzner/check.sh | tr -d '\n')
git archive "$rev" | ssh -o BatchMode=yes "${1:?specify the SSH target}" \
  "docker run -i --rm --init --network none --cap-drop ALL --security-opt no-new-privileges \
    --cpus 4 --memory 4g --pids-limit 512 --entrypoint sh zircon-ci:2.339.1 \
    -ec 'mkdir /tmp/zircon && cd /tmp/zircon && tar xf - && echo $script | base64 -d > /tmp/check.sh && sh /tmp/check.sh $rev'"

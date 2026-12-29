#!/bin/bash
# Test a local commit using the installed build image, without a remote push.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
rev=$(git rev-parse HEAD)
git archive "$rev" | ssh -o BatchMode=yes "${1:?specify the SSH target}" \
  "docker --context rootless run -i --rm --init --network none --cap-drop ALL --security-opt no-new-privileges \
    --cpus 4 --memory 4g --pids-limit 512 erson-zircon-ci:local $rev"

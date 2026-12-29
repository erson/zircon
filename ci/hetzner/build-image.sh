#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
tar cf - Dockerfile check.sh | docker --context rootless build -t erson-zircon-ci:local -

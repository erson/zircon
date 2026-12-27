#!/bin/sh
# Each benchmark owns its loopback listener and validates every body.
set -eu
cd "$(dirname "$0")/.."
run_load() {
    bin/zircon bench www --duration "$1" --connections "$2" --json
}
case ${1:-all} in
    light) run_load 2s 10 ;;
    medium) run_load 4s 50 ;;
    heavy) run_load 6s 100 ;;
    sustained) run_load 60s 32 ;;
    memory) python3 test/backpressure.py ;;
    # Loopback is exempt from rate limits. Exercise the limiter directly.
    ratelimit) make test-unit ;;
    all)
        for mode in light medium heavy sustained memory ratelimit; do
            "$0" "$mode"
        done ;;
    *) echo 'Expected light, medium, heavy, sustained, memory or ratelimit' >&2; exit 2 ;;
esac

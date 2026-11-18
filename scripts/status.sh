#!/usr/bin/env bash
# Print every local node's role/term/leader once:  scripts/status.sh [N]
# Live view:  watch -n 0.5 scripts/status.sh
cd "$(dirname "$0")/.."
N=${1:-3}
for ((i = 0; i < N; i++)); do
    ./src/ctl 127.0.0.1 $((12000 + i)) status || true
done

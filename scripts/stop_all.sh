#!/usr/bin/env bash
# Stop every local node started by run_local.sh (uses the pid files).
cd "$(dirname "$0")/.."
for f in logs/node_*.pid; do
    [[ -f $f ]] || continue
    kill -9 "$(cat "$f")" 2>/dev/null && echo "stopped $(basename "$f" .pid)"
    rm -f "$f"
done

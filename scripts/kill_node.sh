#!/usr/bin/env bash
# kill -9 one local node (simulates a crash):  scripts/kill_node.sh <id>
set -euo pipefail
cd "$(dirname "$0")/.."
pid=$(cat "logs/node_$1.pid")
kill -9 "$pid" && echo "killed node $1 (pid $pid)"

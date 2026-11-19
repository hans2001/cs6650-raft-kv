#!/usr/bin/env bash
# Start an N-node cluster on localhost (default 3), logs in ./logs/.
#   scripts/run_local.sh [N]
# Stop everything:  scripts/stop_all.sh      Kill one node:  scripts/kill_node.sh <id>
set -euo pipefail
cd "$(dirname "$0")/.."

N=${1:-3}
BASE_PORT=12000
mkdir -p logs

for ((i = 0; i < N; i++)); do
    args=()
    for ((j = 0; j < N; j++)); do
        [[ $j -eq $i ]] && continue
        args+=("$j" 127.0.0.1 $((BASE_PORT + j)))
    done
    ./src/server $((BASE_PORT + i)) "$i" $((N - 1)) "${args[@]}" logs \
        > "logs/node_$i.out" 2>&1 &
    echo "node $i  pid $!  port $((BASE_PORT + i))"
    echo $! > "logs/node_$i.pid"
done

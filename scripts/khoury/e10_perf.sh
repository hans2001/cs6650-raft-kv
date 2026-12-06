#!/usr/bin/env bash
# Cost of persistence (S1) on Khoury: KV throughput / latency with fsync on vs off, 3 nodes.
#   scripts/khoury/e10_perf.sh [secs=8]     -> results/persist_perf.csv
cd "$(dirname "$0")/../.."; source scripts/khoury/hosts.sh
SECS=${1:-8}; KH=scripts/khoury/kh.sh; mkdir -p results
echo "persist,threads,throughput,p50_ms,p99_ms" > results/persist_perf.csv
for P in 0 1; do
    RAFT_PERSIST=$P bash $KH start 3; sleep 2
    for th in 1 16 64 128 256; do
        line=$(bash $KH on $C1 "./src/client cluster_khoury3.conf $th 100000000 /tmp/p.jsonl 10 50 $SECS")
        echo "persist=$P threads=$th: $line"
        python3 - "$P" "$th" "$line" >> results/persist_perf.csv <<'PY'
import re, sys
p, th, line = sys.argv[1:4]
f = dict(re.findall(r"(\w+)=([\d.]+)", line))
print(f"{p},{th},{f['throughput']},{f['p50_ms']},{f['p99_ms']}")
PY
    done
    bash $KH stop
done

#!/usr/bin/env bash
# E5 on Khoury: KV throughput and latency vs client threads, 3 vs 5 nodes.
# Client on the first KH_CLIENTS host; 50% PUT / 50% GET, 10 keys per thread, <secs> per point.
#   scripts/khoury/e5_perf.sh [secs=8]      -> results/e5_perf.csv
cd "$(dirname "$0")/../.."; source scripts/khoury/hosts.sh
SECS=${1:-8}; KH=scripts/khoury/kh.sh; mkdir -p results
echo "nodes,threads,ops,ok,throughput,p50_ms,p99_ms" > results/e5_perf.csv
for N in 3 5; do
    bash $KH start $N; sleep 2
    for th in 1 2 4 8 16 32 64 128 256 512; do
        line=$(bash $KH on $C1 "./src/client cluster_khoury$N.conf $th 100000000 /tmp/e5.jsonl 10 50 $SECS")
        echo "N=$N threads=$th: $line"
        python3 - "$N" "$th" "$line" >> results/e5_perf.csv <<'PY'
import re, sys
n, th, line = sys.argv[1], sys.argv[2], sys.argv[3]
f = dict(re.findall(r"(\w+)=([\d.]+)", line))
print(f"{n},{th},{f['ops']},{f['ok']},{f['throughput']},{f['p50_ms']},{f['p99_ms']}")
PY
    done
    bash $KH stop
done

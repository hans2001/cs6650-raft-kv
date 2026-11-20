#!/usr/bin/env bash
# E10 (local, S1 persistence): kill -9 EVERY node under load, restart them all.
# Expect: no acknowledged write lost (E2 check over the whole run, before and after the
# crash), commit after recovery >= commit before the crash, identical logs, and each
# node logged "recovered" with its old term and log.
cd "$(dirname "$0")/.."
N=${1:-3}; CONF=cluster_local.conf; [[ $N -eq 5 ]] && CONF=cluster_local5.conf
scripts/stop_all.sh >/dev/null 2>&1; rm -rf logs; mkdir -p logs
(cd src && make clean >/dev/null && make debug 2>&1 | grep -E "warning|error"; echo "build(debug) ${PIPESTATUS[0]}")
scripts/run_local.sh $N >/dev/null; sleep 1.5

./src/client $CONF 4 1000000 logs/hist.jsonl 10 50 14 > logs/client.out &
CP=$!
sleep 4
before=$(for i in $(seq 0 $((N-1))); do ./src/ctl 127.0.0.1 $((12000+i)) dumplog | sed -n 's/^commit=\([0-9]*\).*/\1/p'; done | sort -n | tail -1)
for i in $(seq 0 $((N-1))); do kill -9 "$(cat logs/node_$i.pid)"; done
echo "killed all $N nodes; highest commit before the crash: $before"
sleep 2
for i in $(seq 0 $((N-1))); do mv logs/node_$i.out logs/node_${i}_life1.out; done
scripts/run_local.sh $N >/dev/null
echo "restarted all $N nodes"
wait $CP; sleep 1

echo "--- client:"; cat logs/client.out
python3 scripts/check_e2.py logs/hist.jsonl --allow-failed
bash scripts/check_hashes.sh $CONF
after=$(./src/ctl 127.0.0.1 12000 dumplog | sed -n 's/^commit=\([0-9]*\).*/\1/p')
echo "commit after recovery: $after (before crash: $before) -> $([[ $after -ge $before ]] && echo OK || echo LOST)"
grep -h '"recovered"' logs/events_*.jsonl | sed 's/.*"node"/  node/'
python3 scripts/analyze.py check logs
scripts/stop_all.sh >/dev/null
echo "--- sanitizer / errors:"; grep -l -E "ERROR: AddressSanitizer|runtime error" logs/*.out 2>/dev/null || echo none
(cd src && make clean >/dev/null && make >/dev/null 2>&1)

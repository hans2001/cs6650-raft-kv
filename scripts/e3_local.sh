#!/usr/bin/env bash
# E3 (local, 3 nodes): isolate the leader in a minority, write to it, heal.
# Expect: no commit in the minority, its entries overwritten after heal, identical hashes,
# 0 E2 violations, <= 1 leader per term. Run from anywhere: scripts/e3_local.sh
cd "$(dirname "$0")/.."
scripts/stop_all.sh >/dev/null 2>&1; rm -rf logs; mkdir -p logs
(cd src && make clean >/dev/null && make debug 2>&1 | grep -E "warning|error"; echo "build(debug) ${PIPESTATUS[0]}")
scripts/run_local.sh 3 >/dev/null; sleep 1.5
L=-1; for i in 0 1 2; do ./src/ctl 127.0.0.1 $((12000+i)) status | grep -q role=leader && L=$i; done
LP=$((12000+L)); echo "old leader = node$L"

./src/client cluster_local.conf 2 600 logs/histE3.jsonl > logs/client.out & CP=$!
sleep 1
bash scripts/partition.sh cluster_local.conf $L
echo "--- write 5 entries straight into the minority leader's log:"
for k in 1 2 3 4 5; do ./src/ctl 127.0.0.1 $LP propose "PUT minority_k$k lost"; done
sleep 2.5
echo "--- during partition:"; scripts/status.sh
bash scripts/heal.sh cluster_local.conf
wait $CP; sleep 1
echo "--- after heal:"; scripts/status.sh
for i in 0 1 2; do echo "node$i $(./src/ctl 127.0.0.1 $((12000+i)) dumplog)"; done
echo "--- client:"; cat logs/client.out
python3 scripts/check_e2.py logs/histE3.jsonl
python3 scripts/analyze.py leaders logs; python3 scripts/analyze.py check logs
python3 - "$L" <<'PY'
import json,sys
L=int(sys.argv[1])
ev=[json.loads(l) for l in open(f'logs/events_{L}.jsonl')]
blk=[e['ts_ms'] for e in ev if e['event']=='blocked' and e['peers']]
heal=[e['ts_ms'] for e in ev if e['event']=='blocked' and not e['peers']]
props=[e for e in ev if e['event']=='propose' and blk and blk[0] < e['ts_ms'] < heal[0]]
idx=[p['index'] for p in props]
commits_in=[e['index'] for e in ev if e['event']=='commit' and blk[0] < e['ts_ms'] < heal[0]]
print(f"old leader node{L}: {len(props)} entries proposed while isolated (indexes {min(idx)}..{max(idx)}, term {props[0]['term']}),",
      f"commits while isolated: {len(commits_in)}")
ops=[json.loads(l) for l in open('logs/histE3.jsonl')]
print("client ops that needed >1 attempt:", sum(o['attempts']>1 for o in ops),
      " slowest op ms:", max(o['end_ms']-o['start_ms'] for o in ops))
PY
scripts/stop_all.sh >/dev/null
echo "--- sanitizer / errors:"; grep -l -E "ERROR|runtime error" logs/*.out || echo none
(cd src && make clean >/dev/null && make >/dev/null 2>&1)

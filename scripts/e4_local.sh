#!/usr/bin/env bash
# E4 (local, 5 nodes, under load): kill the leader + 1 follower (3 left -> keeps working),
# then a 3rd node (2 left -> writes stop), then restart one (3 again -> writes resume).
# Expect: 0 acknowledged writes lost (0 E2 violations), a gap in completed ops while
# only 2 nodes are up, identical hashes on the live nodes, <= 1 leader per term.
cd "$(dirname "$0")/.."
N=5
scripts/stop_all.sh >/dev/null 2>&1; rm -rf logs; mkdir -p logs
(cd src && make clean >/dev/null && make debug 2>&1 | grep -E "warning|error"; echo "build(debug) ${PIPESTATUS[0]}")
scripts/run_local.sh $N >/dev/null; sleep 2

leader() { for i in $(seq 0 $((N-1))); do ./src/ctl 127.0.0.1 $((12000+i)) status 2>/dev/null | grep -q role=leader && echo $i; done | head -1; }
restart() {
    local i=$1 args=()
    for ((j = 0; j < N; j++)); do [[ $j -eq $i ]] && continue; args+=("$j" 127.0.0.1 $((12000+j))); done
    ./src/server $((12000+i)) "$i" $((N-1)) "${args[@]}" logs > "logs/node_${i}_restart.out" 2>&1 &
    echo $! > "logs/node_$i.pid"
}
mark() { echo "{\"t\":$(date +%s%3N),\"what\":\"$1\"}" >> logs/marks.jsonl; echo "[$1]"; }

timeout 120 ./src/client cluster_local5.conf 4 1500 logs/histE4.jsonl > logs/client.out & CP=$!
mark start; sleep 2

L=$(leader); F=$(( (L + 1) % N ))
scripts/kill_node.sh $L >/dev/null; scripts/kill_node.sh $F >/dev/null
mark "killed leader $L + follower $F (3 alive)"; sleep 3

T=$(( (L + 2) % N ))
scripts/kill_node.sh $T >/dev/null
mark "killed $T (2 alive, no majority)"; sleep 4

restart $T
mark "restarted $T (3 alive)"
wait $CP; sleep 1
mark end

echo "--- status:"; scripts/status.sh $N 2>/dev/null
for i in $(seq 0 $((N-1))); do echo "node$i $(timeout 3 ./src/ctl 127.0.0.1 $((12000+i)) dumplog 2>/dev/null || echo DOWN)"; done
echo "--- client:"; cat logs/client.out
python3 scripts/check_e2.py logs/histE4.jsonl --allow-failed
python3 scripts/analyze.py leaders logs; python3 scripts/analyze.py check logs
python3 - <<'PY'
import json
marks=[json.loads(l) for l in open('logs/marks.jsonl')]
t0=marks[0]['t']
ops=[json.loads(l) for l in open('logs/histE4.jsonl')]
done=[(o['end_ms']-t0)//1000 for o in ops if o['ok']]
last=max(done)
print("ops completed per second (s: count) -- marks:", ", ".join(f"{(m['t']-t0)/1000:.1f}s {m['what']}" for m in marks[1:-1]))
print("  " + "  ".join(f"{s}:{done.count(s)}" for s in range(0, last + 1)))
print("failed ops:", sum(not o['ok'] for o in ops), " slowest ok op ms:", max(o['end_ms']-o['start_ms'] for o in ops if o['ok']))
PY
scripts/stop_all.sh >/dev/null
echo "--- sanitizer / errors:"; grep -l -E "ERROR|runtime error" logs/*.out || echo none
(cd src && make clean >/dev/null && make >/dev/null 2>&1)

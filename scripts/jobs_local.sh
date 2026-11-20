#!/usr/bin/env bash
# Layer 2 end-to-end (local): E6 crashed workers, E7 late duplicate, E8 leader crash.
#   scripts/jobs_local.sh [n_jobs=300] [work_ms=200] [workers=8] [nodes=3]
# Timeline: submit jobs, start workers; t=2 s kill -9 two workers (their leases expire,
# jobs go to others); t=4 s SIGSTOP one worker for 4 s (> lease), so its COMPLETE
# arrives late; t=5 s kill -9 the Raft leader. Then wait until every job is DONE.
# Pass: done == n_jobs, every job has exactly ONE accepted COMPLETE ("OK") across all
# worker logs, live nodes have the same hash, <= 1 leader per term.
cd "$(dirname "$0")/.."
NJ=${1:-300}; WMS=${2:-200}; NW=${3:-8}; N=${4:-3}
CONF=cluster_local.conf; [[ $N -eq 5 ]] && CONF=cluster_local5.conf
scripts/stop_all.sh >/dev/null 2>&1; pkill -f "src/worker " 2>/dev/null; rm -rf logs; mkdir -p logs
(cd src && make clean >/dev/null && make debug 2>&1 | grep -E "warning|error"; echo "build(debug) ${PIPESTATUS[0]}")
scripts/run_local.sh $N >/dev/null; sleep 2
mark() { echo "{\"t\":$(date +%s%3N),\"what\":\"$1\"}" >> logs/marks.jsonl; echo "[$1]"; }
leader() { for i in $(seq 0 $((N-1))); do timeout 2 ./src/ctl 127.0.0.1 $((12000+i)) status 2>/dev/null | grep -q role=leader && echo $i; done | head -1; }

./src/jobctl $CONF submit $NJ $WMS
mark start
for w in $(seq 1 $NW); do ./src/worker $CONF $w logs/worker_$w.jsonl 120 & echo $! > logs/worker_$w.pid; done

sleep 2; kill -9 "$(cat logs/worker_1.pid)" "$(cat logs/worker_2.pid)"; mark "killed workers 1,2"
sleep 2; kill -STOP "$(cat logs/worker_3.pid)"; mark "paused worker 3 (4 s > lease)"
sleep 1; L=$(leader); scripts/kill_node.sh "$L" >/dev/null; mark "killed raft leader node$L"
sleep 3; kill -CONT "$(cat logs/worker_3.pid)"; mark "resumed worker 3"

for t in $(seq 1 120); do
    s=$(timeout 15 ./src/jobctl $CONF stats); [[ $s == *"done=$NJ "* ]] && break; sleep 1
done
mark "all done"; sleep 1
for w in $(seq 3 $NW); do kill "$(cat logs/worker_$w.pid)" 2>/dev/null; done; sleep 0.5

echo "--- stats: $s"
for i in $(seq 0 $((N-1))); do echo "node$i $(timeout 3 ./src/ctl 127.0.0.1 $((12000+i)) dumplog 2>/dev/null || echo DOWN)"; done
python3 scripts/analyze.py check logs
python3 - "$NJ" <<'PY'
import json, glob, sys, collections
nj = int(sys.argv[1])
recs = []
for f in glob.glob('logs/worker_*.jsonl'):
    recs += [json.loads(l) for l in open(f) if l.strip()]
ok = collections.Counter(r['job'] for r in recs if r['status'] == 'OK')
status = collections.Counter(r['status'] for r in recs)
twice = [j for j, c in ok.items() if c > 1]
missing = [j for j in range(1, nj + 1) if ok[j] == 0]
print(f"attempts by status: {dict(status)}")
print(f"jobs with exactly one OK: {sum(1 for j in range(1, nj+1) if ok[j] == 1)}/{nj}  "
      f"accepted twice: {len(twice)}  never accepted: {len(missing)}")
marks = [json.loads(l) for l in open('logs/marks.jsonl')]
t0 = marks[0]['t']
done = [(r['t'] - t0) // 1000 for r in recs if r['status'] == 'OK']
print("jobs completed per second:", "  ".join(f"{s}:{done.count(s)}" for s in range(0, max(done) + 1)))
print("marks:", ", ".join(f"{(m['t'] - t0) / 1000:.1f}s {m['what']}" for m in marks[1:]))
print("RESULT:", "PASS" if not twice and not missing else "FAIL")
PY
scripts/stop_all.sh >/dev/null
echo "--- sanitizer / errors:"; grep -l -E "ERROR: AddressSanitizer|runtime error" logs/*.out 2>/dev/null || echo none
(cd src && make clean >/dev/null && make >/dev/null 2>&1)

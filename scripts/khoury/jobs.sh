#!/usr/bin/env bash
# Layer 2 on Khoury. Workers run on the 3 KH_CLIENTS hosts (worker k on host (k-1) % 3).
#   scripts/khoury/jobs.sh timeline   E6/E7/E8: 5 nodes, 8 workers, 600 jobs x 200 ms;
#                                     t=3 s kill workers 1,2; t=5 s SIGSTOP worker 3 for 4 s;
#                                     t=7 s kill the Raft leader -> results/jobs_timeline.csv
#   scripts/khoury/jobs.sh scale      E9: 3 nodes, 1..16 workers, 40 x workers jobs x 100 ms
#                                     -> results/e9_workers.csv
cd "$(dirname "$0")/../.."; source scripts/khoury/hosts.sh
KH=scripts/khoury/kh.sh; WHOSTS=("${CLIENT_HOSTS[@]}"); WDIR=/tmp/raftq_w; mkdir -p results
whost() { echo "${WHOSTS[$(( ($1 - 1) % 3 ))]}"; }
start_workers() {   # <n_workers> <conf>
    for h in "${WHOSTS[@]}"; do bash $KH on "$h" "pkill -9 -u \$(id -un) -f '^./src/worker '; rm -rf $WDIR; mkdir -p $WDIR"; done
    for ((k = 1; k <= $1; k++)); do
        bash $KH on "$(whost $k)" "(nohup ./src/worker $2 $k $WDIR/worker_$k.jsonl 600 > /dev/null 2>&1 < /dev/null & echo \$! > $WDIR/worker_$k.pid)"
    done
}
wsig() { bash $KH on "$(whost $2)" "date +%s%3N; kill $1 \$(cat $WDIR/worker_$2.pid)" | head -1; }
wait_done() {   # <conf> <n_jobs>
    for t in $(seq 1 300); do
        s=$(bash $KH on $C1 "timeout 15 ./src/jobctl $1 stats")
        [[ $s == *"done=$2 "* ]] && { echo "$s"; return; }
        sleep 1
    done
    echo "TIMEOUT $s"
}
now() { bash $KH on $C1 "date +%s%3N"; }

case "${1:-}" in
timeline)
    RAW=results/raw/jobs_timeline; rm -rf "$RAW"; mkdir -p "$RAW"
    C=cluster_khoury5.conf; NJ=600
    bash $KH start 5; sleep 2
    bash $KH on $C1 "./src/jobctl $C submit $NJ 200"
    t0=$(now); start_workers 8 $C
    echo "{\"t\":$t0,\"what\":\"start\"}" > "$RAW/marks.jsonl"
    sleep 3; a=$(wsig -9 1); wsig -9 2 >/dev/null; echo "{\"t\":$a,\"what\":\"kill workers 1+2\"}" >> "$RAW/marks.jsonl"
    sleep 2; a=$(wsig -STOP 3); echo "{\"t\":$a,\"what\":\"pause worker 3\"}" >> "$RAW/marks.jsonl"
    sleep 2; L=$(bash $KH leader); a=$(bash $KH kill "$L" | head -1); echo "{\"t\":$a,\"what\":\"kill raft leader\"}" >> "$RAW/marks.jsonl"
    sleep 2; a=$(wsig -CONT 3); echo "{\"t\":$a,\"what\":\"resume worker 3\"}" >> "$RAW/marks.jsonl"
    final=$(wait_done $C $NJ); echo "stats: $final"
    bash $KH on $C1 "bash scripts/check_hashes.sh $C"
    for h in "${WHOSTS[@]}"; do bash $KH on "$h" "cd $WDIR && cat worker_*.jsonl" >> "$RAW/workers.jsonl"; done
    bash $KH collect "$RAW"; bash $KH stop
    python3 - "$RAW" "$NJ" <<'PY'
import json, sys, collections
raw, nj = sys.argv[1], int(sys.argv[2])
recs = [json.loads(l) for l in open(f"{raw}/workers.jsonl") if l.strip()]
marks = [json.loads(l) for l in open(f"{raw}/marks.jsonl")]
t0 = marks[0]["t"]
ok = collections.Counter(r["job"] for r in recs if r["status"] == "OK")
st = collections.Counter(r["status"] for r in recs)
print(f"attempts: {dict(st)}; exactly one OK: {sum(ok[j] == 1 for j in range(1, nj + 1))}/{nj}; "
      f"twice: {sum(c > 1 for c in ok.values())}; never: {sum(ok[j] == 0 for j in range(1, nj + 1))}")
sec = collections.Counter((r["t"] - t0) // 1000 for r in recs if r["status"] == "OK")
with open("results/jobs_timeline.csv", "w") as f:
    f.write("second,jobs_done\n")
    for s in range(0, max(sec) + 1):
        f.write(f"{s},{sec[s]}\n")
with open("results/jobs_timeline_marks.csv", "w") as f:
    f.write("second,event\n")
    for m in marks[1:]:
        f.write(f"{(m['t'] - t0) / 1000:.2f},{m['what']}\n")
print("per second:", " ".join(f"{s}:{sec[s]}" for s in range(0, max(sec) + 1)))
print("marks:", ", ".join(f"{(m['t'] - t0) / 1000:.1f}s {m['what']}" for m in marks[1:]))
PY
    ;;
scale)
    C=cluster_khoury3.conf
    echo "workers,jobs,work_ms,seconds,jobs_per_s,ideal_jobs_per_s" > results/e9_workers.csv
    for W in 1 2 4 8 16; do
        NJ=$((40 * W)); bash $KH start 3; sleep 2
        bash $KH on $C1 "./src/jobctl $C submit $NJ 100" > /dev/null
        start_workers $W $C
        final=$(wait_done $C $NJ)
        logs=$(for h in "${WHOSTS[@]}"; do bash $KH on "$h" "cat $WDIR/worker_*.jsonl 2>/dev/null"; done)
        # span from the first lease to the last accepted COMPLETE, from the workers' own logs
        secs=$(python3 -c "
import json, sys
r = [json.loads(l) for l in sys.stdin if l.strip()]
ok = [x for x in r if x['status'] == 'OK']
print((max(x['t'] for x in ok) - min(x['leased_ms'] for x in r)) / 1000)" <<<"$logs")
        echo "W=$W jobs=$NJ: ${secs}s  $final"
        python3 -c "print(f'$W,$NJ,100,$secs,{$NJ / $secs:.1f},{$W * 10}')" >> results/e9_workers.csv
        bash $KH stop
    done
    ;;
*) sed -n '2,7p' "$0"; exit 1 ;;
esac

#!/usr/bin/env bash
# E3 and E4 on Khoury (client and ctl on the first KH_CLIENTS host).
#   scripts/khoury/e3_e4.sh e3   3 nodes: isolate the leader, write 5 entries into it, heal
#   scripts/khoury/e3_e4.sh e4   5 nodes: kill leader + 1, then a 3rd (no majority), restart one
cd "$(dirname "$0")/../.."; source scripts/khoury/hosts.sh
KH=scripts/khoury/kh.sh; mkdir -p results/raw
now() { bash $KH on $C1 "date +%s%3N"; }
client_bg() {   # <conf> <threads> <seconds> <hist>
    bash $KH on $C1 "(nohup ./src/client $1 $2 100000000 $4 10 50 $3 > $4.out 2>&1 < /dev/null &)"
}

case "${1:-}" in
e3)
    RAW=results/raw/e3; rm -rf "$RAW"; mkdir -p "$RAW"; C=cluster_khoury3.conf
    bash $KH start 3; sleep 2
    L=$(bash $KH leader); LIP=$(awk -v i="$L" '$1 == i { print $2 }' $C); echo "old leader = node$L"
    client_bg $C 2 12 /tmp/e3.jsonl; sleep 1
    bash $KH on $C1 "bash scripts/partition.sh $C $L; for k in 1 2 3 4 5; do ./src/ctl $LIP $KH_PORT propose 'PUT minority_k\$k lost'; done"
    sleep 3
    bash $KH on $C1 "grep -v ^# $C | while read -r id ip port _; do timeout 2 ./src/ctl \$ip \$port status; done"
    bash $KH on $C1 "bash scripts/heal.sh $C"
    sleep 10
    bash $KH on $C1 "cat /tmp/e3.jsonl.out; python3 scripts/check_e2.py /tmp/e3.jsonl; bash scripts/check_hashes.sh $C; cp /tmp/e3.jsonl /tmp/raftq/ 2>/dev/null"
    bash $KH collect "$RAW"; bash $KH stop
    python3 scripts/analyze.py check "$RAW"
    python3 - "$RAW" "$L" <<'PY'
import json, sys
raw, L = sys.argv[1], int(sys.argv[2])
ev = [json.loads(l) for l in open(f"{raw}/events_{L}.jsonl")]
blk = [e["ts_ms"] for e in ev if e["event"] == "blocked" and e["peers"]]
heal = [e["ts_ms"] for e in ev if e["event"] == "blocked" and not e["peers"]]
props = [e for e in ev if e["event"] == "propose" and blk[0] < e["ts_ms"] < heal[0]]
commits = [e for e in ev if e["event"] == "commit" and blk[0] < e["ts_ms"] < heal[0]]
print(f"old leader node{L}: {len(props)} entries appended while isolated, {len(commits)} committed while isolated")
PY
    ;;
e4)
    RAW=results/raw/e4; rm -rf "$RAW"; mkdir -p "$RAW"; C=cluster_khoury5.conf
    bash $KH start 5; sleep 2
    t0=$(now); client_bg $C 4 20 /tmp/e4.jsonl
    echo "{\"t\":$t0,\"what\":\"start\"}" > "$RAW/marks.jsonl"
    sleep 3; L=$(bash $KH leader); F=$(( (L + 1) % 5 )); T=$(( (L + 2) % 5 ))
    a=$(bash $KH kill $L | head -1); bash $KH kill $F > /dev/null
    echo "{\"t\":$a,\"what\":\"kill leader + 1 (3 alive)\"}" >> "$RAW/marks.jsonl"
    sleep 4; a=$(bash $KH kill $T | head -1); echo "{\"t\":$a,\"what\":\"kill a 3rd (2 alive)\"}" >> "$RAW/marks.jsonl"
    sleep 5; a=$(now); bash $KH restart $T; echo "{\"t\":$a,\"what\":\"restart one (3 alive)\"}" >> "$RAW/marks.jsonl"
    sleep 12
    bash $KH on $C1 "cat /tmp/e4.jsonl.out; python3 scripts/check_e2.py /tmp/e4.jsonl --allow-failed; bash scripts/check_hashes.sh $C"
    bash $KH on $C1 "cat /tmp/e4.jsonl" > "$RAW/hist.jsonl"
    bash $KH collect "$RAW"; bash $KH stop
    python3 scripts/analyze.py check "$RAW"
    python3 - "$RAW" <<'PY'
import json, sys, collections
raw = sys.argv[1]
marks = [json.loads(l) for l in open(f"{raw}/marks.jsonl")]
t0 = marks[0]["t"]
ops = [json.loads(l) for l in open(f"{raw}/hist.jsonl") if l.strip()]
sec = collections.Counter((o["end_ms"] - t0) // 1000 for o in ops if o["ok"])
with open("results/e4_timeline.csv", "w") as f:
    f.write("second,ops_done\n")
    for s in range(0, max(sec) + 1):
        f.write(f"{s},{sec[s]}\n")
with open("results/e4_marks.csv", "w") as f:
    f.write("second,event\n")
    for m in marks[1:]:
        f.write(f"{(m['t'] - t0) / 1000:.2f},{m['what']}\n")
print("ops per second:", " ".join(f"{s}:{sec[s]}" for s in range(0, max(sec) + 1)))
print("marks:", ", ".join(f"{(m['t'] - t0) / 1000:.1f}s {m['what']}" for m in marks[1:]))
print("failed ops:", sum(not o["ok"] for o in ops))
PY
    ;;
*) sed -n '2,4p' "$0"; exit 1 ;;
esac

#!/usr/bin/env bash
# E1 on Khoury: kill -9 the leader <runs> times (3 nodes); failover time = first
# became_leader after the kill minus the kill time (both taken on the Khoury machines).
#   scripts/khoury/e1_failover.sh [runs=30]      -> results/e1_failover.csv
cd "$(dirname "$0")/../.."; source scripts/khoury/hosts.sh
RUNS=${1:-30}; KH=scripts/khoury/kh.sh; RAW=results/raw/e1; mkdir -p results "$RAW"; rm -f "$RAW"/*
bash $KH start 3; sleep 2
: > "$RAW/kills.txt"
for ((r = 1; r <= RUNS; r++)); do
    L=""; for t in 1 2 3 4 5 6; do L=$(bash $KH leader); [[ -n "$L" ]] && break; sleep 0.5; done
    [[ -z "$L" ]] && { echo "run $r: no leader"; continue; }
    kt=$(bash $KH kill "$L" | head -1)
    echo "$kt $L" >> "$RAW/kills.txt"
    sleep 1.5; bash $KH restart "$L"; sleep 1.5
    echo -n "."
done
echo
bash $KH collect "$RAW"; bash $KH stop
python3 - "$RAW" <<'PY'
import json, glob, sys, statistics as st
raw = sys.argv[1]
ev = []
for f in glob.glob(f"{raw}/events_*.jsonl"):
    ev += [json.loads(l) for l in open(f) if l.strip()]
leaders = sorted((e["ts_ms"], e["node"], e["term"]) for e in ev if e["event"] == "became_leader")
rows = []
for line in open(f"{raw}/kills.txt"):
    kt, dead = map(int, line.split())
    nxt = next(((t, n, term) for t, n, term in leaders if t > kt and n != dead), None)
    if nxt:
        rows.append((kt, dead, nxt[1], nxt[2], nxt[0] - kt))
with open("results/e1_failover.csv", "w") as out:
    out.write("kill_ms,dead_leader,new_leader,new_term,failover_ms\n")
    for r in rows:
        out.write(",".join(map(str, r)) + "\n")
fo = sorted(r[4] for r in rows)
q = lambda p: fo[min(len(fo) - 1, int(p * len(fo)))]
terms = {}
for t, n, term in leaders:
    terms.setdefault(term, set()).add(n)
print(f"E1: {len(fo)} failovers  min={fo[0]} median={st.median(fo):.0f} p90={q(0.9)} max={fo[-1]} ms;",
      f"terms with >1 leader: {sum(len(v) > 1 for v in terms.values())}")
PY

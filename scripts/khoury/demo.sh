#!/usr/bin/env bash
# Live demo for the presentation video (run ON a Khoury machine, e.g. linux-080, after kh.sh sync).
# One screen that refreshes twice a second: the 5 Raft nodes (role, term, commit), the job
# counters, and per worker: its state, the job it holds, that lease's time left, jobs done. Faults are injected on a timer and announced on screen:
#   t=5 s  kill -9 workers 1 and 2      t=12 s pause worker 3 (SIGSTOP, longer than its 3 s lease)
#   t=20 s kill -9 the Raft leader      t=28 s resume worker 3 (its late COMPLETE gets DUP)
# SAY lines: what to say, filled with real values, each printed only once its effect is seen.
# Faults are 7-8 s apart so each effect (lease expiry after 3 s) is visible before the next one.
# Ends when every job is DONE, then prints the exactly-once check and stops everything.
#   scripts/khoury/demo.sh [jobs=900] [work_ms=300]
cd "$(dirname "$0")/../.."; source scripts/khoury/hosts.sh
KH=scripts/khoury/kh.sh; C=cluster_khoury5.conf; NJ=${1:-900}; WMS=${2:-300}; WDIR=/tmp/raftq_w
WH=("${CLIENT_HOSTS[@]}")
whost() { echo "${WH[$(( ($1 - 1) % 3 ))]}"; }
wsig() { bash $KH on "$(whost $2)" "kill $1 \$(cat $WDIR/worker_$2.pid)" >/dev/null 2>&1; }
now_ms() { echo $(( $(date +%s%N) / 1000000 )); }
SAYS=()
MV=()
NOTE=()   # per worker: where its lost job went / which job it took over
WST=(- running running running running running running running running)   # set by this script

leader_id() {
    grep -v '^#' $C | while read -r id ip port _; do
        timeout 1 ./src/ctl "$ip" "$port" status 2>/dev/null | grep -q role=leader && echo "$id"
    done | head -1
}

screen() {
    local t=$1 stats=$2 wk=$3 now; now=$(now_ms); CUR_LEADER=""
    [[ -t 1 ]] && printf '\033[H\033[2J'
    printf 'RaftQueue live demo  |  %d jobs x %d ms, 8 workers, 5 Raft nodes  |  t = %5.1f s\n\n' "$NJ" "$WMS" "$t"
    printf '  %-6s %-10s %-9s %-6s %s\n' NODE HOST ROLE TERM COMMIT
    while read -r id ip port _ host; do
        [[ -z "$id" || "$id" == \#* ]] && continue
        s=$(timeout 1 ./src/ctl "$ip" "$port" status 2>/dev/null)
        if [[ -z "$s" ]]; then printf '  %-6s %-10s %-9s\n' "node$id" "${NODE_HOSTS[$id]}" "DOWN"; continue; fi
        role=$(sed -n 's/.*role=\([a-z]*\).*/\1/p' <<<"$s"); term=$(sed -n 's/.*term=\([0-9]*\).*/\1/p' <<<"$s")
        commit=$(sed -n 's/.*commit=\([0-9]*\).*/\1/p' <<<"$s")
        if [[ -z "$role" ]]; then printf '  %-6s %-10s %-9s\n' "node$id" "${NODE_HOSTS[$id]}" "DOWN"; continue; fi
        [[ $role == leader ]] && { role="LEADER *"; CUR_LEADER=$id; CUR_TERM=$term; }
        printf '  %-6s %-10s %-9s %-6s %s\n' "node$id" "${NODE_HOSTS[$id]}" "$role" "$term" "$commit"
    done < $C
    printf '\n  jobs: %s\n\n' "$stats"
    printf '  %-7s %-9s %-10s %-11s %-6s %s\n' WORKER STATE "HOLDS JOB" "LEASE LEFT" DONE "JOB MOVES"
    for ((k = 1; k <= 8; k++)); do
        local e job until nd left
        e=$(tr ' ' '\n' <<<"$wk" | sed -n "s/^w$k=//p"); IFS=, read -r job until nd <<<"$e"
        if [[ -z $job || $job == - ]]; then job=-; left=-
        else left=$(awk -v u="$until" -v n="$now" 'BEGIN { d = (u - n) / 1000; if (d < 0) d = 0; printf "%.1f s", d }'); fi
        printf '  %-7s %-9s %-10s %-11s %-6s %s\n' "w$k" "${WST[$k]}" "$job" "$left" "${nd:-0}" "${NOTE[$k]}"
    done
    printf '\n'
    local n=${#SAYS[@]} i
    for ((i = 0; i < n; i++)); do
        if (( i == n - 1 )); then [[ -t 1 ]] && printf '\033[1m'; printf '  >> SAY  %s\n' "${SAYS[$i]}"; [[ -t 1 ]] && printf '\033[0m'
        else printf '     say  %s\n' "${SAYS[$i]}"; fi
    done
}

bash $KH stop >/dev/null 2>&1
bash $KH start 5 >/dev/null 2>&1; sleep 2
./src/jobctl $C submit "$NJ" "$WMS" >/dev/null
for h in "${WH[@]}"; do bash $KH on "$h" "pkill -9 -u \$(id -un) -f '^./src/worker '; rm -rf $WDIR; mkdir -p $WDIR" >/dev/null 2>&1; done
for ((k = 1; k <= 8; k++)); do
    bash $KH on "$(whost $k)" "(nohup ./src/worker $C $k $WDIR/worker_$k.jsonl 600 > /dev/null 2>&1 < /dev/null & echo \$! > $WDIR/worker_$k.pid)" >/dev/null 2>&1
done

held() { local j; j=$(tr ' ' '\n' <<<"$1" | sed -n "s/^w$2=\([^,]*\),.*/\1/p"); echo "${j:--}"; }
# moved <job> <old worker...>: prints the worker that now holds or finished <job>, if not one of the old ones
moved() {
    local j=$1; shift; local r st w; r=$(timeout 2 ./src/jobctl $C job "$j" 2>/dev/null); st=${r%%,*}; w=${r#*,}
    [[ $st == LEASED || $st == DONE ]] || return 1
    for o in "$@"; do [[ $w == "$o" ]] && return 1; done
    echo "$w"
}
say() { SAYS+=("t=$(awk -v t="$(( $(now_ms) - t0 ))" 'BEGIN { printf "%.1f", t / 1000 }')  $1"); }
jlist() { local s="" n=0; for j in "$@"; do [[ $j == - ]] && continue; n=$((n+1)); s+="${s:+ and }$j"; done; (( n == 0 )) && return; (( n == 1 )) && echo "job $s" || echo "jobs $s"; }

t0=$(now_ms); step=0; final=""; KILL_T=""; FAIL_MS=""; L=""; SAYS=(); J12=(); J3=-; obsA=0; obsB=0; obsD=0
SAYS+=("t=0.0  Top: the five Raft nodes, on ${NODE_HOSTS[0]} to ${NODE_HOSTS[4]}. Middle: the job counters. Bottom: one row per worker, with its job and lease time left.")
while :; do
    t=$(( $(now_ms) - t0 ))
    if (( step == 0 && t >= 5000 )); then
        w=$(timeout 3 ./src/jobctl $C workers 2>/dev/null); J12=($(held "$w" 1) $(held "$w" 2))
        wsig -9 1; wsig -9 2; WST[1]=KILLED; WST[2]=KILLED
        jl=$(jlist "${J12[@]}")
        if [[ -n $jl ]]; then say "Workers 1 and 2 are killed. They still hold ${jl}. Watch the lease count down."
        else say "Workers 1 and 2 are killed."; obsA=1; fi
        step=1
    fi
    if (( step == 1 && t >= 12000 )); then
        bash $KH on "$(whost 3)" "bash scripts/khoury/pause_holding.sh $WDIR $C 3" >/dev/null 2>&1; WST[3]=PAUSED
        w=$(timeout 3 ./src/jobctl $C workers 2>/dev/null); J3=$(held "$w" 3)
        if [[ $J3 != - ]]; then say "Worker 3 is paused, holding job ${J3}."; else say "Worker 3 is paused."; obsB=1; fi
        step=2
    fi
    if (( step == 2 && t >= 20000 )); then
        L=$(leader_id); bash $KH kill "$L" >/dev/null 2>&1; KILL_T=$(( $(now_ms) - t0 ))
        say "Now we kill the leader, node${L}."; step=3
    fi
    if (( step == 3 && t >= 28000 )); then
        wsig -CONT 3; WST[3]=running
        if [[ $J3 != - ]]; then say "Worker 3 wakes up, and reports job ${J3}."; else say "Worker 3 wakes up."; fi
        step=4
    fi
    stats=$(timeout 3 ./src/jobctl $C stats 2>/dev/null); wk=$(timeout 3 ./src/jobctl $C workers 2>/dev/null)
    # captions that appear only once the predicted effect is actually seen
    if (( step >= 1 && obsA == 0 )); then
        msg=""; all=1
        for i in 0 1; do
            j=${J12[$i]}; [[ $j == - ]] && continue
            if [[ -z ${MV[$i]} ]]; then
                m=$(moved "$j" w1 w2) || { all=0; continue; }
                MV[$i]=$m; n=${m#w}; NOTE[$((i + 1))]="job $j -> $m"; NOTE[$n]="${NOTE[$n]:+${NOTE[$n]}, }took job $j from w$((i + 1))"
            fi
            msg+="${msg:+, }job $j went to ${MV[$i]}"
        done
        (( all )) && { say "Leases ran out. ${msg^}."; obsA=1; }
    fi
    if (( step >= 2 && obsB == 0 )); then
        if m=$(moved "$J3" w3); then
            n=${m#w}; NOTE[3]="${NOTE[3]:+${NOTE[3]}, }job $J3 -> $m"; NOTE[$n]="${NOTE[$n]:+${NOTE[$n]}, }took job $J3 from w3"
            say "Its lease ran out too. Job ${J3} went to ${m}."; obsB=1
        fi
    fi
    screen "$(awk -v t="$t" 'BEGIN { print t / 1000 }')" "$stats" "$wk"
    if [[ -n $KILL_T && -z $FAIL_MS && -n $CUR_LEADER && $CUR_LEADER != "$L" ]]; then
        FAIL_MS=$(( $(now_ms) - t0 - KILL_T ))
        say "New leader: node${CUR_LEADER}, term ${CUR_TERM}, about ${FAIL_MS} ms after the kill. And done keeps going up."
    fi
    if (( step >= 4 && obsD == 0 )) && [[ $stats =~ dup=([0-9]+) ]] && (( BASH_REMATCH[1] >= 1 )); then
        say "dup is now ${BASH_REMATCH[1]}: its late result was rejected."; obsD=1
    fi
    [[ $stats == *"done=$NJ "* && $step -ge 4 && ( $obsD == 1 || $J3 == - || $t -gt 35000 ) ]] && { final=$stats; break; }
    (( t > 180000 )) && { echo "TIMEOUT"; break; }
    sleep 0.5
done
screen "$(awk -v t="$(( $(now_ms) - t0 ))" 'BEGIN { print t / 1000 }')" "$stats" "$wk"

recs=$(for h in "${WH[@]}"; do bash $KH on "$h" "cat $WDIR/worker_*.jsonl 2>/dev/null"; done)
python3 -c "
import json, sys, collections
nj = int(sys.argv[1])
r = [json.loads(l) for l in sys.stdin if l.strip()]
ok = collections.Counter(x['job'] for x in r if x['status'] == 'OK')
st = collections.Counter(x['status'] for x in r)
once = sum(ok[j] == 1 for j in range(1, nj + 1))
note = {'w1': 'killed at t=5 s', 'w2': 'killed at t=5 s', 'w3': 'paused t=12..28 s'}
per = collections.defaultdict(collections.Counter)
for x in r: per[x['worker']][x['status']] += 1
print('\n  PER WORKER    OK   DUP  LOST')
for w in sorted(per, key=lambda w: int(w[1:])):
    c = per[w]; print(f'  {w:<10} {c[\"OK\"]:>5} {c[\"DUP\"]:>5} {c[\"LOST\"]:>5}   {note.get(w, \"\")}')
print(f'\n  RESULT: {once}/{nj} jobs accepted exactly once; duplicates accepted: {sum(c > 1 for c in ok.values())}; late results answered DUP: {st[\"DUP\"]}')
if once == nj and not any(c > 1 for c in ok.values()):
    print(f'\n  >> SAY  And the last line: {nj} out of {nj} jobs, accepted exactly once. So that is everything we predicted.')
" "$NJ" <<<"$recs"
[[ -n $FAIL_MS ]] && echo "  Leader failover: new leader seen ${FAIL_MS} ms after kill -9 (upper bound, refresh-limited)"
bash $KH stop >/dev/null 2>&1

#!/usr/bin/env bash
# Randomized fault test (local, 5 nodes, debug build with sanitizers).
#   scripts/chaos_local.sh [rounds=5] [seconds_per_round=20] [first_seed=1]
# Each round: 4 client threads run while, every 0.3-1.5 s, a random fault is applied:
# random partition, heal, pause a node (SIGSTOP), resume, kill -9 a node, restart it
# (it recovers term, vote and log from disk: S1). At most 2 nodes paused or dead at once.
# A round passes if: 0 E2 violations, <= 1 leader per term, and after healing all
# nodes converge to the same commit/hash and accept new writes.
cd "$(dirname "$0")/.."
ROUNDS=${1:-5}; SECS=${2:-20}; SEED0=${3:-1}; N=5; CONF=cluster_local5.conf
(cd src && make clean >/dev/null && make debug 2>&1 | grep -E "warning|error"; echo "build(debug) ${PIPESTATUS[0]}")

pid() { cat "logs/node_$1.pid"; }
restart() {
    local i=$1 args=()
    for ((j = 0; j < N; j++)); do [[ $j -eq $i ]] && continue; args+=("$j" 127.0.0.1 $((12000+j))); done
    ./src/server $((12000+i)) "$i" $((N-1)) "${args[@]}" logs >> "logs/node_$i.out" 2>&1 &
    echo $! > "logs/node_$i.pid"
}
dumps() { for i in $(seq 0 $((N-1))); do timeout 3 ./src/ctl 127.0.0.1 $((12000+i)) dumplog 2>/dev/null || echo DOWN; done; }

fail_rounds=0
for ((r = 0; r < ROUNDS; r++)); do
    seed=$((SEED0 + r)); RANDOM=$seed
    scripts/stop_all.sh >/dev/null 2>&1; rm -rf logs; mkdir -p logs
    scripts/run_local.sh $N >/dev/null; sleep 2
    timeout $((SECS + 30)) ./src/client $CONF 4 1000000 logs/hist.jsonl 10 50 $SECS > logs/client.out &
    CP=$!
    paused=(); dead=(); actions=()
    end=$((SECONDS + SECS))
    while ((SECONDS < end)); do
        sleep "$(printf '0.%d' $((3 + RANDOM % 12)))"
        roll=$((RANDOM % 100))
        down=$(( ${#paused[@]} + ${#dead[@]} ))
        if ((roll < 30)); then
            size=$((1 + RANDOM % 2)); side=()
            for x in $(shuf -i 0-$((N-1)) -n $size --random-source=<(yes $RANDOM)); do side+=("$x"); done
            bash scripts/partition.sh $CONF "${side[@]}" >/dev/null; actions+=("part[${side[*]}]")
        elif ((roll < 50)); then
            bash scripts/heal.sh $CONF >/dev/null; actions+=("heal")
        elif ((roll < 65)); then
            x=$((RANDOM % N))
            if ((down < 2)) && [[ " ${paused[*]} ${dead[*]} " != *" $x "* ]]; then kill -STOP "$(pid $x)"; paused+=("$x"); actions+=("pause$x"); fi
        elif ((roll < 75)); then
            if ((${#paused[@]} > 0)); then x=${paused[0]}; kill -CONT "$(pid $x)"; paused=("${paused[@]:1}"); actions+=("resume$x"); fi
        elif ((roll < 90)); then
            x=$((RANDOM % N))
            if ((down < 2)) && [[ " ${paused[*]} ${dead[*]} " != *" $x "* ]]; then kill -9 "$(pid $x)"; dead+=("$x"); actions+=("kill$x"); fi
        else
            if ((${#dead[@]} > 0)); then x=${dead[0]}; restart "$x"; dead=("${dead[@]:1}"); actions+=("restart$x"); fi
        fi
    done
    for x in "${paused[@]}"; do kill -CONT "$(pid $x)"; done
    for x in "${dead[@]}"; do restart "$x"; done
    bash scripts/heal.sh $CONF >/dev/null
    wait $CP

    converged=no
    for t in $(seq 1 15); do
        sleep 1
        # converged = all nodes up, same log at a common index, commits within 10 of each other
        d=$(bash scripts/check_hashes.sh $CONF); hrc=$?
        spread=$(grep -o 'commit=[0-9]*' <<<"$d" | cut -d= -f2 | sort -n | sed -n '1p;$p' | paste -sd' ' | awk '{print $2-$1}')
        if [[ $hrc -eq 0 ]] && ! grep -q DOWN <<<"$d" && [[ ${spread:-99} -le 10 ]]; then converged=yes; break; fi
    done
    timeout 30 ./src/client $CONF 1 20 logs/probe.jsonl > logs/probe.out 2>&1; probe=$?
    e2=$(python3 scripts/check_e2.py logs/hist.jsonl --allow-failed); e2rc=$?
    lt=$(python3 scripts/analyze.py check logs); ltrc=$?
    san=$(grep -l -E "ERROR: AddressSanitizer|runtime error" logs/*.out 2>/dev/null | wc -l)
    ok=PASS; [[ $e2rc -ne 0 || $ltrc -ne 0 || $converged != yes || $probe -ne 0 || $san -ne 0 ]] && ok=FAIL && fail_rounds=$((fail_rounds+1))
    echo "round $r seed $seed: $ok | faults=${#actions[@]} | $(head -c 60 logs/client.out | sed 's/ p50.*//') | $e2 | $lt | converged=$converged probe_rc=$probe sanitizer_files=$san"
    if [[ $ok == FAIL ]]; then
        echo "  faults: ${actions[*]}"; dumps | sed 's/^/  /'; mkdir -p chaos_fail; cp -r logs "chaos_fail/seed_$seed"
    fi
done
scripts/stop_all.sh >/dev/null 2>&1
echo "chaos: $((ROUNDS - fail_rounds))/$ROUNDS rounds passed"
(cd src && make clean >/dev/null && make >/dev/null 2>&1)

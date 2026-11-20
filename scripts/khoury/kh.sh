#!/usr/bin/env bash
# Drive a Raft cluster on the Khoury Linux machines from a laptop (WSL), over ssh -J.
# Nodes run on linux-075.. (node i on linux-0(75+i)); clients/workers on linux-080..082.
# The home directory is NFS-shared, so one build is visible everywhere; logs go to the
# machine's local /tmp/raftq (not NFS) and are copied back with `collect`.
#
#   scripts/khoury/kh.sh sync                  copy the working tree to ~/cs6650-raft-kv and build
#   scripts/khoury/kh.sh start <N>             start N nodes (3 or 5), fresh logs
#   scripts/khoury/kh.sh stop                  stop all nodes, workers and clients
#   scripts/khoury/kh.sh kill|pause|resume|restart <i>
#   scripts/khoury/kh.sh leader                print the leader's node id
#   scripts/khoury/kh.sh on <host-suffix> <cmd>   run <cmd> in the repo on linux-0<suffix>
#   scripts/khoury/kh.sh collect <local dir>   copy every node's /tmp/raftq/* into <local dir>
set -uo pipefail
cd "$(dirname "$0")/../.."
USER_AT=hans2001
SSH=(ssh -o BatchMode=yes -o ConnectTimeout=10 -o ControlMaster=auto
     -o "ControlPath=$HOME/.ssh/cm-%r@%h:%p" -o ControlPersist=15m -J khoury-login)
NODE_HOSTS=(075 076 077 078 079)
PORT=12000
LOGDIR=/tmp/raftq
STATE=.khoury_n     # remembers N for kill/restart/leader

host() { echo "$USER_AT@linux-$1.khoury.northeastern.edu"; }
ip() { echo "10.200.125.$((10#$1))"; }
on() { local h=$1; shift; "${SSH[@]}" "$(host "$h")" "cd ~/cs6650-raft-kv && $*"; }
nodes() { cat "$STATE" 2>/dev/null || echo 3; }

server_cmd() {
    local i=$1 n=$2 args=""
    for ((j = 0; j < n; j++)); do
        [[ $j -eq $i ]] && continue
        args="$args $j $(ip ${NODE_HOSTS[$j]}) $PORT"
    done
    echo "mkdir -p $LOGDIR && (RAFT_PERSIST=${RAFT_PERSIST:-1} nohup ./src/server $PORT $i $((n - 1))$args $LOGDIR > $LOGDIR/node_$i.out 2>&1 < /dev/null & echo \$! > $LOGDIR/node_$i.pid)"
}

case "${1:-}" in
sync)
    git ls-files -z | tar --null -T - -cf - | "${SSH[@]}" "$(host 075)" \
        "mkdir -p ~/cs6650-raft-kv && cd ~/cs6650-raft-kv && tar -xf - && cd src && make clean >/dev/null && make 2>&1 | grep -E 'warning|error'; echo build \${PIPESTATUS[0]}"
    ;;
start)
    n=${2:-3}; echo "$n" > "$STATE"
    for ((i = n; i < ${#NODE_HOSTS[@]}; i++)); do on "${NODE_HOSTS[$i]}" "pkill -u $USER_AT -f '^./src/server ' ; rm -rf $LOGDIR" & done
    for ((i = 0; i < n; i++)); do on "${NODE_HOSTS[$i]}" "pkill -u $USER_AT -f '^./src/server ' ; rm -rf $LOGDIR; $(server_cmd $i $n)" & done
    wait
    ;;
stop)
    for h in "${NODE_HOSTS[@]}" 080 081 082; do on "$h" "pkill -u $USER_AT -CONT -f '^./src/server '; pkill -9 -u $USER_AT -f '^./src/(server|worker|client|jobctl) '" & done
    wait
    ;;
kill)    h=${NODE_HOSTS[$2]}; on "$h" "date +%s%3N; kill -9 \$(cat $LOGDIR/node_$2.pid)" ;;
pause)   h=${NODE_HOSTS[$2]}; on "$h" "date +%s%3N; kill -STOP \$(cat $LOGDIR/node_$2.pid)" ;;
resume)  h=${NODE_HOSTS[$2]}; on "$h" "date +%s%3N; kill -CONT \$(cat $LOGDIR/node_$2.pid)" ;;
restart) h=${NODE_HOSTS[$2]}; on "$h" "$(server_cmd "$2" "$(nodes)")" ;;
leader)
    n=$(nodes)
    on 080 "for ((i = 0; i < $n; i++)); do timeout 2 ./src/ctl 10.200.125.\$((75 + i)) $PORT status 2>/dev/null | grep -q role=leader && echo \$i; done | head -1"
    ;;
on) h=$2; shift 2; on "$h" "$*" ;;
collect)
    dest=$2; mkdir -p "$dest"; n=$(nodes)
    for h in "${NODE_HOSTS[@]:0:$n}"; do
        "${SSH[@]}" "$(host "$h")" "cd $LOGDIR 2>/dev/null && tar -cf - . 2>/dev/null" | tar -xf - -C "$dest" 2>/dev/null
    done
    ;;
*) sed -n '2,15p' "$0"; exit 1 ;;
esac

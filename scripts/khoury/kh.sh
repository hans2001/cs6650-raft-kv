#!/usr/bin/env bash
# Drive a Raft cluster on the Khoury Linux machines over ssh.
# Normal use: log in to any Khoury machine (e.g. linux-080), cd into the repository (it must be
# under your NFS home directory so every machine sees the same build), and run the commands
# below. Hosts, user and jump host come from scripts/khoury/hosts.sh (override with env vars).
# Node i runs on the i-th host of KH_NODES; logs go to each machine's local /tmp/raftq.
#
#   scripts/khoury/kh.sh check                 test password-less ssh to every host
#   scripts/khoury/kh.sh conf                  resolve host IPs -> cluster_khoury3.conf / cluster_khoury5.conf
#   scripts/khoury/kh.sh sync                  conf + build (from a laptop: also copy the tree over)
#   scripts/khoury/kh.sh start <N>             start N nodes (3 or 5), fresh logs and fresh disk state
#   scripts/khoury/kh.sh stop                  stop all nodes, workers and clients
#   scripts/khoury/kh.sh kill|pause|resume|restart <i>
#   scripts/khoury/kh.sh leader                print the leader's node id
#   scripts/khoury/kh.sh on <host> <cmd>       run <cmd> in the repository on <host> (e.g. linux-080)
#   scripts/khoury/kh.sh collect <local dir>   copy every node's /tmp/raftq/* into <local dir>
set -uo pipefail
cd "$(dirname "$0")/../.."
source scripts/khoury/hosts.sh
SSH=(ssh -o BatchMode=yes -o ConnectTimeout=10 -o StrictHostKeyChecking=accept-new
     -o ControlMaster=auto -o "ControlPath=/tmp/kh-%r@%h:%p" -o ControlPersist=15m)
[[ -n "$KH_JUMP" ]] && SSH+=(-J "$KH_JUMP")
LOGDIR=/tmp/raftq
STATE=.khoury_n     # remembers N for kill/restart/leader
CONF5=cluster_khoury5.conf

host() {    # linux-080 | 080 | full name  ->  user@full.name
    local h=$1
    [[ $h =~ ^[0-9]+$ ]] && h=linux-$h
    [[ $h == *.* ]] || h=$h.$KH_DOMAIN
    echo "$KH_USER@$h"
}
on() { local h=$1; shift; "${SSH[@]}" "$(host "$h")" "cd $KH_REPO && $*"; }
nodes() { cat "$STATE" 2>/dev/null || echo 3; }
node_ip() { awk -v i="$1" '$1 == i { print $2 }' "$CONF5"; }

resolve() {   # <host> -> IPv4 address (the server's peer list takes IPs, not names)
    local h=$1; [[ $h == *.* ]] || h=$h.$KH_DOMAIN
    if [[ -z "$KH_JUMP" ]]; then getent ahostsv4 "$h" | awk 'NR == 1 { print $1 }'
    else "${SSH[@]}" "$(host "$C1")" "getent ahostsv4 $h" | awk 'NR == 1 { print $1 }'; fi
}

write_conf() {
    local ips=() h ip
    for h in "${NODE_HOSTS[@]}"; do
        ip=$(resolve "$h"); [[ -z "$ip" ]] && { echo "cannot resolve $h" >&2; exit 1; }
        ips+=("$ip")
    done
    for n in 3 5; do
        (( ${#ips[@]} < n )) && continue
        { echo "# Khoury, $n nodes (written by scripts/khoury/kh.sh conf from KH_NODES)"
          for ((i = 0; i < n; i++)); do echo "$i ${ips[$i]} $KH_PORT   # ${NODE_HOSTS[$i]}"; done
        } > "cluster_khoury$n.conf"
    done
    echo "conf: ${NODE_HOSTS[*]:0:5} -> ${ips[*]}"
}

server_cmd() {
    local i=$1 n=$2 args=""
    for ((j = 0; j < n; j++)); do
        [[ $j -eq $i ]] && continue
        args="$args $j $(node_ip $j) $KH_PORT"
    done
    echo "mkdir -p $LOGDIR && (RAFT_PERSIST=${RAFT_PERSIST:-1} nohup ./src/server $KH_PORT $i $((n - 1))$args $LOGDIR > $LOGDIR/node_$i.out 2>&1 < /dev/null & echo \$! > $LOGDIR/node_$i.pid)"
}
KILL_ALL="pkill -u \$(id -un) -CONT -f '^./src/server '; pkill -9 -u \$(id -un) -f '^./src/(server|worker|client|jobctl) '"

case "${1:-}" in
check)
    rc=0
    for h in "${NODE_HOSTS[@]}" "${CLIENT_HOSTS[@]}"; do
        if out=$("${SSH[@]}" "$(host "$h")" "cd $KH_REPO && test -x src/server && echo ok-build || echo ok-no-build" 2>&1); then
            echo "$h: $out"
        else echo "$h: FAILED ($out)"; rc=1; fi
    done
    exit $rc
    ;;
conf) write_conf ;;
sync)
    write_conf
    if [[ -n "$KH_JUMP" ]]; then
        git ls-files -z | tar --null -T - -cf - | "${SSH[@]}" "$(host "${NODE_HOSTS[0]}")" \
            "mkdir -p $KH_REPO && cd $KH_REPO && tar -xf - && cd src && make clean >/dev/null && make 2>&1 | grep -E 'warning|error'; echo build \${PIPESTATUS[0]}"
    else
        [[ "$(pwd -P)" == "$(cd ~ && pwd -P)"/* ]] || echo "WARNING: $(pwd -P) is not under your home directory; the other machines will not see this build" >&2
        make -C src clean >/dev/null && make -C src 2>&1 | grep -E 'warning|error'; echo "build ${PIPESTATUS[0]}"
    fi
    # NFS caches "file not found" for a while: wait until every machine sees the new binaries
    for h in "${NODE_HOSTS[@]}" "${CLIENT_HOSTS[@]}"; do
        on "$h" "for t in \$(seq 60); do test -x src/server && test -x src/worker && exit 0; sleep 1; done; exit 1" \
            || echo "WARNING: $h does not see the build in $KH_REPO" >&2
    done
    echo "sync: all hosts see the build"
    ;;
start)
    n=${2:-3}; echo "$n" > "$STATE"
    [[ -s "$CONF5" ]] || write_conf
    for ((i = n; i < ${#NODE_HOSTS[@]}; i++)); do on "${NODE_HOSTS[$i]}" "pkill -u \$(id -un) -f '^./src/server ' ; rm -rf $LOGDIR" & done
    for ((i = 0; i < n; i++)); do on "${NODE_HOSTS[$i]}" "pkill -u \$(id -un) -f '^./src/server ' ; rm -rf $LOGDIR; $(server_cmd $i $n)" & done
    wait
    ;;
stop)
    for h in "${NODE_HOSTS[@]}" "${CLIENT_HOSTS[@]}"; do on "$h" "$KILL_ALL" & done
    wait
    ;;
kill)    on "${NODE_HOSTS[$2]}" "date +%s%3N; kill -9 \$(cat $LOGDIR/node_$2.pid)" ;;
pause)   on "${NODE_HOSTS[$2]}" "date +%s%3N; kill -STOP \$(cat $LOGDIR/node_$2.pid)" ;;
resume)  on "${NODE_HOSTS[$2]}" "date +%s%3N; kill -CONT \$(cat $LOGDIR/node_$2.pid)" ;;
restart) on "${NODE_HOSTS[$2]}" "$(server_cmd "$2" "$(nodes)")" ;;
leader)
    n=$(nodes)
    on "$C1" "grep -v '^#' cluster_khoury$n.conf | while read -r id ip port _; do timeout 2 ./src/ctl \$ip \$port status 2>/dev/null | grep -q role=leader && echo \$id; done | head -1"
    ;;
on) h=$2; shift 2; on "$h" "$*" ;;
collect)
    dest=$2; mkdir -p "$dest"; n=$(nodes)
    for h in "${NODE_HOSTS[@]:0:$n}"; do
        "${SSH[@]}" "$(host "$h")" "cd $LOGDIR 2>/dev/null && tar -cf - . 2>/dev/null" | tar -xf - -C "$dest" 2>/dev/null
    done
    ;;
*) sed -n '2,17p' "$0"; exit 1 ;;
esac

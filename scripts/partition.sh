#!/usr/bin/env bash
# Simulate a network partition with the nodes' block lists (no root needed).
#   scripts/partition.sh <cluster.conf> <id> [<id>...]
# The listed ids form one side, every other node in cluster.conf the other side.
# Each node is told to block the whole other side, so no RequestVote /
# AppendEntries crosses the cut in either direction. Clients are NOT blocked.
# Heal with scripts/heal.sh <cluster.conf>.
set -euo pipefail
cd "$(dirname "$0")/.."
conf=$1; shift
side_a=" $* "

ids=(); ips=(); ports=()
while read -r id ip port _; do
    [[ -z "${id:-}" || "$id" == \#* ]] && continue
    ids+=("$id"); ips+=("$ip"); ports+=("$port")
done < "$conf"

a=(); b=()
for id in "${ids[@]}"; do
    if [[ "$side_a" == *" $id "* ]]; then a+=("$id"); else b+=("$id"); fi
done

for k in "${!ids[@]}"; do
    id=${ids[$k]}
    if [[ "$side_a" == *" $id "* ]]; then other=("${b[@]}"); else other=("${a[@]}"); fi
    timeout 2 ./src/ctl "${ips[$k]}" "${ports[$k]}" block "${other[@]}" > /dev/null || echo "node $id: no reply"
done
echo "partition: [${a[*]}] | [${b[*]}]"

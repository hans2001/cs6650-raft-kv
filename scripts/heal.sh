#!/usr/bin/env bash
# Undo scripts/partition.sh: every node in cluster.conf clears its block list.
#   scripts/heal.sh <cluster.conf>
cd "$(dirname "$0")/.."
while read -r id ip port _; do
    [[ -z "${id:-}" || "$id" == \#* ]] && continue
    timeout 2 ./src/ctl "$ip" "$port" unblock > /dev/null || echo "node $id: no reply"
done < "$1"
echo "healed"

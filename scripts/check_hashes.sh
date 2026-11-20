#!/usr/bin/env bash
# Compare the committed logs of all live nodes at the SAME index (the smallest
# commit among them), since commit keeps moving (LeaseChecker adds EXPIRE entries).
#   scripts/check_hashes.sh <cluster.conf>     exit 0 = all live nodes agree
cd "$(dirname "$0")/.."
ids=(); ips=(); ports=(); commits=()
while read -r id ip port _; do
    [[ -z "${id:-}" || "$id" == \#* ]] && continue
    c=$(timeout 2 ./src/ctl "$ip" "$port" dumplog 2>/dev/null | sed -n 's/^commit=\([0-9]*\).*/\1/p')
    [[ -z "$c" ]] && { echo "node$id DOWN"; continue; }
    ids+=("$id"); ips+=("$ip"); ports+=("$port"); commits+=("$c")
done < "$1"
[[ ${#ids[@]} -eq 0 ]] && { echo "no live nodes"; exit 1; }
min=$(printf '%s\n' "${commits[@]}" | sort -n | head -1)
hashes=()
for k in "${!ids[@]}"; do
    line=$(timeout 2 ./src/ctl "${ips[$k]}" "${ports[$k]}" dumplog "$min")
    echo "node${ids[$k]} $line"
    hashes+=("$(sed -n 's/.*hash=//p' <<<"$line")")
done
n=$(printf '%s\n' "${hashes[@]}" | sort -u | wc -l)
if [[ $n -eq 1 ]]; then echo "hashes: SAME at index $min (${#ids[@]} live nodes)"; exit 0; fi
echo "hashes: DIFFERENT at index $min"; exit 1

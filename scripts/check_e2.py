#!/usr/bin/env python3
"""E2 correctness check on a client history (written by src/client).

    python3 scripts/check_e2.py history.jsonl

Each key has ONE writer thread and PUT values per key are 1, 2, 3, ... so the
key's value only grows. For every successful GET:
  (a) no stale read: value >= the largest PUT acknowledged (end_ms) before the
      GET was sent (start_ms). A smaller value means an acknowledged write was
      lost or the read was served from an old state.
  (b) no invented value: value <= the largest PUT sent (start_ms) before the GET
      returned (end_ms).
Also: every op must have succeeded, and redirects per op are reported (E2 wants
at most 1 while the leader is stable).
Exit code 0 = pass, 1 = violations found.
"""
import json
import sys
from collections import defaultdict


def main(path, allow_failed=False):
    ops = [json.loads(line) for line in open(path) if line.strip()]
    failed = [o for o in ops if not o["ok"]]
    by_key = defaultdict(list)
    for o in ops:
        by_key[o["key"]].append(o)

    violations = []
    for key, kops in by_key.items():
        puts = [o for o in kops if o["op"] == "PUT" and o["ok"]]
        for g in (o for o in kops if o["op"] == "GET" and o["ok"]):
            got = int(g["value"]) if g["value"] else 0
            acked = [int(p["value"]) for p in puts if p["end_ms"] <= g["start_ms"]]
            sent = [int(p["value"]) for p in kops
                    if p["op"] == "PUT" and p["start_ms"] <= g["end_ms"]]
            low, high = max(acked, default=0), max(sent, default=0)
            if got < low:
                violations.append(f"STALE {key}: GET returned {got}, but PUT {low} was acked before it")
            if got > high:
                violations.append(f"INVENTED {key}: GET returned {got}, but max PUT sent was {high}")

    redirects = [o["redirects"] for o in ops]
    print(f"ops={len(ops)} keys={len(by_key)} failed={len(failed)} "
          f"violations={len(violations)} max_redirects={max(redirects, default=0)} "
          f"ops_with_>1_redirect={sum(r > 1 for r in redirects)}")
    for v in violations[:20]:
        print("  " + v)
    return 0 if not violations and (allow_failed or not failed) else 1


if __name__ == "__main__":
    # --allow-failed: E4 kills a majority on purpose, so timed-out ops are expected;
    # only violations count. (A failed PUT may still have been applied: it is in
    # `sent`, so reading its value later is not flagged.)
    args = [a for a in sys.argv[1:] if a != "--allow-failed"]
    if len(args) != 1:
        sys.exit(__doc__)
    sys.exit(main(args[0], allow_failed="--allow-failed" in sys.argv))

#!/usr/bin/env python3
"""Checks and summaries computed from the nodes' event logs (logs/events_*.jsonl).

    python3 scripts/analyze.py check   <log dir>   # safety: at most one leader per term
    python3 scripts/analyze.py leaders <log dir>   # who led which term, and when

Exit code of `check`: 0 = pass, 1 = violation.
"""
import glob
import json
import os
import sys
from collections import defaultdict


def load(log_dir):
    events = []
    for path in glob.glob(os.path.join(log_dir, "events_*.jsonl")):
        with open(path) as f:
            for line in f:
                line = line.strip()
                if line:
                    events.append(json.loads(line))
    events.sort(key=lambda e: e["ts_ms"])
    return events


def leaders_by_term(events):
    by_term = defaultdict(set)
    first_ts = {}
    for e in events:
        if e["event"] == "became_leader":
            by_term[e["term"]].add(e["node"])
            first_ts.setdefault(e["term"], e["ts_ms"])
    return by_term, first_ts


def main():
    if len(sys.argv) != 3 or sys.argv[1] not in ("check", "leaders"):
        sys.exit(__doc__)
    events = load(sys.argv[2])
    by_term, first_ts = leaders_by_term(events)
    if sys.argv[1] == "leaders":
        t0 = events[0]["ts_ms"] if events else 0
        for term in sorted(by_term):
            print(f"term {term}: leader {sorted(by_term[term])} at +{first_ts[term] - t0} ms")
        return 0
    bad = {t: sorted(n) for t, n in by_term.items() if len(n) > 1}
    print(f"terms with a leader={len(by_term)} terms with >1 leader={len(bad)}")
    for t, nodes in sorted(bad.items()):
        print(f"  VIOLATION term {t}: leaders {nodes}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

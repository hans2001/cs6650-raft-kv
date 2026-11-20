# RaftQueue — dev notes

> Full step-by-step module spec (steps 1–6, interfaces + done criteria): `SPEC.md`.

## Layout
| File | What | Status |
|---|---|---|
| `src/Socket.*` | TCP connect/send/recv (+ `SetTimeout` for clients) | from PA3 |
| `src/Wire.*` | `PutInt`/`GetInt` (from PA3) + `PutString` + framing `[type][len][payload]` | done |
| `src/RaftMessages.*` | RequestVote / AppendEntries / Status / Propose / DumpLog / Client structs | done |
| `src/PeerClient.*` | one outgoing connection per peer, auto-reconnect (replaces PA3 `ServerPeerStub`) | done |
| `src/EventLog.*` | one JSON line per event → `logs/events_<id>.jsonl` | done |
| `src/RaftNode.*` | Raft (election, replication, commit, apply, WaitApplied) | steps 1–2 done; `HandleClientRequest` **TODO(Hans)** |
| `src/StateMachine.*` | KV store fed by ApplierLoop (`PUT k v` / `GET k`) | `Apply` **TODO(Hans)** |
| `src/RaftClient.*` | client library: redirect to leader, retry, timeouts; `LoadClusterConf` | done |
| `src/ServerMain.cpp` | arg parsing (PA3 format), listener, thread per connection, dispatch | done |
| `src/CtlMain.cpp` | `./ctl <ip> <port> status \| propose '<cmd>' \| dumplog` | done |
| `src/ClientMain.cpp` | `./client <cluster.conf> <threads> <ops> <history.jsonl> [keys] [put%]` (E2/E5 load) | done |
| `scripts/` | `run_local.sh [N]`, `status.sh [N]`, `kill_node.sh <id>`, `stop_all.sh`, `check_e2.py <history>` | done |
| `cluster_local.conf` | `<id> <ip> <port>` for the local 3-node cluster | done |

## Build & run (WSL locally, Khoury Linux for real runs)
```
cd src && make            # or: make debug  (ASan + UBSan)
cd .. && scripts/run_local.sh 3
scripts/status.sh         # or: watch -n 0.5 scripts/status.sh
scripts/kill_node.sh 1
scripts/stop_all.sh
```
Smoke test 2026-11-16 (WSL, g++ 13.3): builds; 3 nodes start, `status` answers, killed node shows DOWN.
Khoury check 2026-11-19 (linux-075/076/077, g++ 8.5.0): `make` builds with 0 warnings; no libubsan
there, so use `make debug SAN=address` / `make test SAN=address`. Home dir is NFS-shared, so one build
is visible on every machine. Machine-to-machine ssh has no key; launch from the laptop with
`ssh -J khoury-login linux-0XX...`. Socket uses `inet_addr`, so pass IPs (10.200.125.75 etc.), not hostnames.
Multi-machine run (one node per machine, port 12000): election, 50 proposals committed on all 3,
kill -9 leader → new leader term+1 with all 50, restarted node catches up. No firewall issue on 12000.

## TODO(Hans) for E1, in this order
1. `BecomeFollower`, `BecomeLeader` (small, used by everything else)
2. `HandleRequestVote` — term rules + up-to-date check (last TERM first, then INDEX)
3. `HandleAppendEntries` — heartbeat part only
4. `StartElection` — parallel RequestVote, count votes, re-check term/role on every reply
5. `SendHeartbeats`

Done when: `run_local.sh 3` → exactly one leader within ~1 s; `kill_node.sh <leader>` →
new leader with a higher term; restart the old leader → it becomes follower.
Then check "≤ 1 leader per term" from `logs/events_*.jsonl`.

## Step 3 + optimizations (2026-11-20)
- `RAFT_ECHO=1 scripts/run_local.sh 3` prints every event to `logs/node_<id>.out` (off by default; the
  event log is now written by a background thread, so disk stalls never block `RaftNode::mu`).
- Perf, local 3 nodes, release build (`./client cluster_local.conf <threads> ...`):

  | threads | before ops/s | before p50 | after ops/s | after p50 |
  |---|---|---|---|---|
  | 1 | 14.5 | 50 ms | 98.8 | 10 ms |
  | 4 | 79.3 | 51 ms | 395 | 10 ms |
  | 16 | 291 | 52 ms | 1589 | 10 ms |

  Before: a new entry waited for the next 50 ms heartbeat. After: Propose triggers replication at the next
  10 ms timer tick, one AppendEntries in flight per peer, next batch sent as soon as a reply arrives.
  The 10 ms floor is now TimerLoop's tick (next step if needed: wake it with a cv instead of polling).
- Open issue: in ~2 of ~10 kill-leader runs, 4 client ops stalled ~2.95 s at the same time, well after
  the new leader was elected (0 failures, 0 E2 violations, hashes equal). Not reproduced in 6 dedicated
  runs. Unverified guess: TCP connect retry (1 s + 2 s). Next: record connect time per op in the client.
- Spontaneous election seen once (1 of 4 benchmark runs on /mnt/c, before the async event log); both
  followers timed out in the same ms, so the leader stalled ~200 ms. Unverified cause: event-log flush
  under `mu` on /mnt/c. Watch for it on Khoury (NFS home): put `logs/` on local disk (/tmp) there.

## Step 4 (2026-11-20)
- Partition without root: `scripts/partition.sh <conf> <ids...>` / `scripts/heal.sh <conf>` (node block lists;
  a blocked peer's RPCs fail both ways; clients are not blocked). `python3 scripts/analyze.py check logs`
  = at most one leader per term.
- Bug found by the partition test, fixed by Hans: `BecomeFollower` did not reset the election timer, so a
  deposed leader started an election ~9 ms after stepping down and evicted the healthy new leader.
- RaftClient: on RETRY move to the next node (a minority leader still thinks it leads and would time out forever).
- E3 (`scripts/e3_local.sh`): old leader got 5 entries while isolated (idx 199-203, term 1), 0 commits in the
  minority; after heal all 3 nodes commit=1200 with the same hash; client 1200/1200 ok, 0 E2 violations;
  4 ops hit the minority leader and recovered after the 2 s timeout (slowest 2058 ms).

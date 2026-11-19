# RaftQueue — dev notes

> Full step-by-step module spec (steps 1–6, interfaces + done criteria): `SPEC.md`.

## Layout
| File | What | Status |
|---|---|---|
| `src/Socket.*` | TCP connect/send/recv | copied from PA3, unchanged |
| `src/Wire.*` | `PutInt`/`GetInt` (from PA3) + `PutString` + framing `[type][len][payload]` | done |
| `src/RaftMessages.*` | RequestVote / AppendEntries / Status structs + Marshal/Unmarshal | done |
| `src/PeerClient.*` | one outgoing connection per peer, auto-reconnect (replaces PA3 `ServerPeerStub`) | done |
| `src/EventLog.*` | one JSON line per event → `logs/events_<id>.jsonl` | done |
| `src/RaftNode.*` | Raft state (Fig. 2), timer loop, RPC wrappers | helpers done, **rules TODO(Hans)** |
| `src/ServerMain.cpp` | arg parsing (PA3 format), listener, thread per connection, dispatch | done |
| `src/CtlMain.cpp` | `./ctl <ip> <port> status` | done |
| `scripts/` | `run_local.sh [N]`, `status.sh [N]`, `kill_node.sh <id>`, `stop_all.sh` | done |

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

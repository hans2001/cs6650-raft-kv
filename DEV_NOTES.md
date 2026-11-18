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
Not yet checked: g++ version on the Khoury cluster supports `-std=c++17`.

## TODO(Hans) for E1, in this order
1. `BecomeFollower`, `BecomeLeader` (small, used by everything else)
2. `HandleRequestVote` — term rules + up-to-date check (last TERM first, then INDEX)
3. `HandleAppendEntries` — heartbeat part only
4. `StartElection` — parallel RequestVote, count votes, re-check term/role on every reply
5. `SendHeartbeats`

Done when: `run_local.sh 3` → exactly one leader within ~1 s; `kill_node.sh <leader>` →
new leader with a higher term; restart the old leader → it becomes follower.
Then check "≤ 1 leader per term" from `logs/events_*.jsonl`.

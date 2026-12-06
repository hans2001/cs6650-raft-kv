# CS6650 Final Report — RaftQueue: a Fault-Tolerant Job Scheduler on Raft

- **Team member:** Chak Sing Ho (solo), project team 3
- **Code:** C++17 (~1,950 lines), unit tests (~380), scripts (~860); everything below was run on the Khoury Linux cluster (linux-075 … linux-082) unless marked *local*.

## 1. Project goal
Evaluation platforms (for example, running thousands of LLM-agent eval tasks) hand many jobs to many workers that can crash or stall, and must record every result exactly once. RaftQueue builds that scheduler in two layers:

1. **Raft-replicated state machine** (Layer 1): leader election, log replication, majority commit, and a linearizable KV service. The scheduler's state survives the crash of any minority of nodes.
2. **Job layer** (Layer 2): workers lease jobs, renew the lease with heartbeats, and report results. A job whose worker crashes is given to another worker when its lease expires, and a late or repeated result never creates a second result.

Jobs are simulated (a worker sleeps for the job's duration); the focus is the distributed system.

## 2. What was achieved

| Goal (plan §2) | Status | Evidence |
|---|---|---|
| G1 Leader election | Done | E1: 30/30 failovers, median 171 ms, ≤ 1 leader per term in every run |
| G2 Log replication + repair | Done | E2 hashes identical; E3 overwrites a minority leader's uncommitted entries |
| G3 KV service with redirect | Done | E2: 0 stale reads, ≤ 1 redirect with a stable leader; E5 up to ~10k ops/s |
| G4 Tolerates f of 2f+1 failures | Done | E4: kill 2 of 5 → keeps serving, 0 lost writes; kill 3 → stops; restart one → resumes |
| G5 Job API in the Raft log | Done | SUBMIT / LEASE / HEARTBEAT / COMPLETE / EXPIRE / STATS commands |
| G6 Lease expiry and reassignment | Done | E6: jobs of killed workers finished by others; all 600 jobs DONE |
| G7 Exactly-once results | Done | E6–E8: every job accepted exactly once (600/600); a late COMPLETE answered DUP |
| S1 Persistence (stretch) | Done | E10: kill all nodes under load, restart → 0 lost writes; fsync cost ≤ 3% below the peak, ~15% at the peak |

## 3. Assumptions
The design is correct under these assumptions; each one says what breaks if it does not hold.

| Area | Assumption | Why it is reasonable / what if it fails |
|---|---|---|
| Node failures | Nodes fail by **crashing** (stop, or pause and resume) and may restart. They never send wrong or malicious messages (no Byzantine faults). | Standard Raft model. A buggy or malicious node could break safety; not handled. |
| How many can fail | At most **f of 2f+1** nodes are down or cut off at a time (1 of 3, 2 of 5). | With f+1 down the cluster stops accepting writes instead of giving wrong answers (shown in E4). |
| Membership | A fixed set of 3 or 5 nodes, given on the command line / in `cluster_*.conf`. | No membership change (a non-goal); adding a node means restarting the cluster with a new list. |
| Network | TCP between nodes; messages may be lost, delayed or reordered across connections, and the network may **partition**. No corruption beyond what TCP detects. | Partitions are simulated with per-node block lists (§4), since we have no root on Khoury. |
| Disk (S1) | After `fsync`/`fdatasync` returns, the data survives a crash. A crash can leave a torn last record, which is detected and dropped on load. | True for local xfs on the Khoury VMs; a disk that lies about fsync would break durability. |
| Clocks | **Safety does not depend on clocks.** Election timeouts only need each node's own timer; lease times are stamped by the leader into the log, so every node applies the same numbers. Lease *expiry* uses the current leader's clock, so we assume the nodes' clocks are roughly in sync (NTP) for good behaviour after a leader change. | If a new leader's clock runs ahead, leases expire early and jobs are re-run sooner; if behind, crashed workers' jobs wait longer. Either way each job still gets exactly one accepted result. |
| Jobs | Results are recorded **exactly once**, but a job may be **executed more than once** (at-least-once execution): a worker that is paused past its lease keeps running while someone else re-runs the job. So jobs must be safe to re-run (idempotent, or without outside side effects). | True for eval jobs (re-running a test gives a new score, nothing else changes); here a job is simulated by sleeping. |
| Workers and clients | Each worker has a unique id; clients and workers are trusted (no authentication). A worker renews its lease (1 s heartbeat) well within the lease time (3 s). | An internal eval platform, not a public service. A worker that cannot heartbeat for 3 s loses its job (designed behaviour, E7). |
| Workload and scale | Small text commands (tens of bytes), thousands to tens of thousands of log entries per run, one node per machine. | The whole log is kept in memory and replayed on restart (no snapshots, §7). |

## 4. Design

**Architecture.** Each Raft node is one process (`server`) on its own machine. Clients, workers and the control tool talk to any node; followers answer `NOT_LEADER` with a hint, and the client library (`RaftClient`) follows hints and retries. Every request is a text command (for example `LEASE w3`) appended to the leader's log; once a majority stores it, every node applies it to its own state machine in log order. Same log + same order + deterministic apply = same state on every node, which is why a new leader continues with exactly the old leader's scheduler state.

**Raft (paper Figure 2).** One mutex protects all Raft state, and no network I/O happens while holding it (copy under the lock, send without it, re-lock and re-check term and role). Threads per node: one per incoming connection, a 10 ms timer loop (elections and heartbeats), an applier, and a lease checker. Details that mattered:
- *Election:* randomized 150–300 ms timeout; a vote resets the timer; the up-to-date check compares the last term first, then the length. A node that steps down from leader also resets its timer (bug 1 in §6).
- *Replication:* per-peer `nextIndex`; the follower checks `prevLogIndex/prevLogTerm`, appends, and truncates **only on a conflict**, so a late, shorter AppendEntries cannot delete entries. On failure it returns its last index as a hint, so the leader jumps back in one round trip instead of one entry per heartbeat.
- *Commit:* the leader commits the largest N stored on a majority **with `log[N].term == currentTerm`** (Figure 8); followers take `min(leaderCommit, last new entry)`, and commitIndex never decreases.
- *Client path:* `Propose` returns (index, term); `WaitApplied` blocks until that index is applied and then checks that `log[index]` still has that term. If a new leader overwrote the entry, the client gets RETRY instead of a wrong "OK". Reads also go through the log (simplest linearizable read).

**Job state machine (Layer 2).** A table `job id → {state, work_ms, worker, lease_until, result}` with three states:

```
SUBMIT -> PENDING --LEASE--> LEASED --COMPLETE (holder)--> DONE
             ^                  |
             +---- EXPIRE ------+   (lease_until <= now)
```

- **Determinism:** the state machine never reads a clock. The leader appends its own time to `LEASE` and `HEARTBEAT`, and its lease checker proposes `EXPIRE <now>` every 500 ms; every node applies the same numbers. `LEASE` picks the lowest-id PENDING job (ordered `std::map`), so all nodes pick the same job.
- **Idempotence:** client retries can apply a command twice. `SUBMIT` of an existing id returns EXISTS; `LEASE` first returns the job the worker already holds, so a retried LEASE cannot grab a second job.
- **Exactly-once:** `COMPLETE` is accepted only from the current lease holder (OK). If the job is already DONE, the answer is DUP and the stored result never changes; if someone else holds it, LOST.

**Persistence (S1).** Each node keeps `currentTerm` and `votedFor` in a small file replaced atomically (write a temp file, fsync, rename) and its log in an append-only file (`<term> <len> <command>` per entry; a conflict truncates it at the first removed entry; a torn last record from a crash is dropped on load). The rule is *durable before visible*: term and vote are saved before a vote reply, an AppendEntries reply or a RequestVote is sent; a follower fsyncs new entries before answering "success"; the leader writes entries on Propose and fsyncs once before each send, so its own copy is durable before any follower can acknowledge it (one fsync per batch, not per request). On start the node loads the files; commit and apply state are rebuilt from the leader as usual.

**Fault injection without root.** Each node keeps a "blocked peers" set (`ctl block` / `unblock`). RPCs to a blocked peer fail at once and RPCs from it are dropped by closing the connection, so the cut holds in both directions; clients are not blocked, which lets E3 write into a minority leader.

## 5. Implementation

| Module | Responsibility |
|---|---|
| `Socket`, `Wire` | TCP and framing `[type][len][payload]` (from PA2/PA3) |
| `RaftMessages` | message structs + marshalling |
| `PeerClient` | one outgoing connection per peer, reconnect on failure |
| `RaftNode` | election, replication, commit, applier, client path, lease checker, block list |
| `StateMachine` | KV map + job table (`Apply`) |
| `EventLog` | one JSON line per event; written by a background thread so disk stalls never block Raft |
| `RaftClient` | client library: leader hints, retries, timeouts |
| `server`, `ctl`, `client`, `worker`, `jobctl` | node, control tool, KV load generator, job worker, job submitter/stats |
| `Storage` | term, vote and log on disk (S1) |
| `tests/raft_unit_test.cpp` | 112 unit checks (Raft handlers, commit and vote rules, job state machine, persistence, power-loss model) |
| `scripts/` | local experiments (E2–E4, Layer 2, chaos), Khoury launcher and experiments (`scripts/khoury/`), checkers, plots |

**Performance changes after measuring.** The first version sent a new entry only with the next 50 ms heartbeat, so every request waited ~50 ms. Changes: `Propose` triggers replication at the next 10 ms timer tick; one AppendEntries in flight per peer (no thread pile-up on a slow peer; entries proposed meanwhile go out as one batch); the next batch is sent as soon as a reply arrives; at most 500 entries per AppendEntries. Local result with 16 client threads: 291 → 1,589 ops/s, p50 52 → 10 ms.

## 6. Evaluation
Setup: nodes on linux-075…079 (one per machine), clients and workers on linux-080…082, release build, election timeout 150–300 ms, heartbeat 50 ms, lease 3 s, worker heartbeat 1 s. Correctness checks used everywhere: **≤ 1 leader per term** (from all nodes' event logs), **identical committed logs** (hash of the committed prefix, compared at a common index), and the **E2 history check** (every GET returns at least the last PUT acknowledged before it started, and never a value nobody wrote).

**E1 — Leader failover (30 runs, 3 nodes).** Kill -9 the leader, measure until a new leader is elected, restart the dead node, repeat.

![E1](figures/e1_failover_cdf.png)

Min 109, median 171, p90 265, max 379 ms; every run elected a new leader and no term had two leaders. Failover ≈ the remaining election timeout (150–300 ms minus up to 50 ms since the last heartbeat) plus one vote round; the tail comes from split votes.

**E5 — KV throughput and latency (1–512 client threads, 3 vs 5 nodes).**

![E5](figures/e5_throughput_latency.png)

Throughput grows linearly up to 64 threads at a flat 10 ms p50 (one timer tick: requests in the same tick go out as one batch), peaks at ~10k ops/s at 128–256 threads, then drops while latency rises. 3 and 5 nodes are almost identical because the leader sends to followers in parallel and waits only for a majority. Caveat: at 512 threads the single 4-core client machine may itself be a bottleneck (not separated).

**E4 — Failures under load (5 nodes, 4 client threads).**

![E4](figures/e4_timeline.png)

Killing the leader and one follower barely changes throughput (3 of 5 is still a majority); killing a third stops all writes (0 ops/s for ~5 s, as it must); restarting one node restores ~384 ops/s. 5,467/5,467 operations succeeded (they waited instead of failing), 0 E2 violations, the 3 live nodes have identical logs.

**E6–E8 — Jobs under worker and leader failures (600 jobs × 200 ms, 8 workers on 3 machines, 5 nodes).** At 4.5 s two workers are killed, at 6.8 s a third is paused (SIGSTOP) for 4 s, longer than its 3 s lease, at 9.0 s the Raft leader is killed, at 11.1 s the paused worker resumes and reports its old job late.

![Jobs](figures/jobs_timeline.png)

All 600 jobs DONE; **every job accepted exactly once (600/600, 0 duplicates, 0 missing)**; the late COMPLETE was answered DUP. Throughput follows the number of live workers (8 → 5 → 6 workers ≈ 37 → 22 → 28 jobs/s, ideal 5 jobs/s per worker); the leader crash is not visible at 1 s resolution because failover takes ~170 ms.

**E9 — Job throughput vs workers (3 nodes, 100 ms jobs).**

![E9](figures/e9_workers.png)

Near-linear: 8.7 → 133 jobs/s from 1 to 16 workers, 83–88 % of ideal. The gap is the two Raft round trips per job (LEASE and COMPLETE, ~10 ms each): 100 / 115 ms ≈ 87 %. The leader was not a bottleneck up to 16 workers.

**E10 — Whole-cluster crash (S1, local, 3 nodes).** Kill -9 all three nodes under a 4-thread load, restart them 2 s later. Every node reloaded its term, vote and log (1,406–1,410 entries, above the 1,402 committed before the crash); all 4,038 operations succeeded with 0 E2 violations across the crash (reads after the restart saw every write acknowledged before it), and the logs are identical.

**Cost of persistence (Khoury, 3 nodes; fsync on vs off via `RAFT_PERSIST=0`).**

| client threads | 1 | 16 | 64 | 128 | 256 |
|---|---|---|---|---|---|
| ops/s, no fsync | 98 | 1,571 | 6,294 | 9,909 | 9,704 |
| ops/s, fsync | 95 | 1,529 | 6,097 | 8,425 | 8,377 |
| cost | 3 % | 3 % | 3 % | 15 % | 14 % |

Batching keeps it small: one fdatasync covers every entry of a 10 ms tick.

**What these tests do and do not show.** `kill -9` kills a process, not the machine: data written but not yet fsynced is still in the OS page cache and reaches the disk anyway. So E10 and the chaos runs check that state is written and reloaded correctly, but they cannot show that fsync happens at the right moment. A real power loss could not be produced on Khoury, so it is covered by a model in the unit tests: a "power loss" truncates the log file to its size at the last fsync, and the tests check that (P7) nothing is left unsynced when an AppendEntries reply is returned and every acknowledged entry survives the cut. Removing the fsync before the reply (mutant M8) makes both checks fail. Term and vote are fsynced inside every save, before the reply. The Khoury VMs' `/tmp` is xfs on a fast virtual disk (fdatasync ≈ 0.25 ms measured), so a slower disk would cost more.

**Correctness summary.**

| Test | Where | Faults | Result |
|---|---|---|---|
| E2 KV history | local | stable leader; leader killed mid-run | 800 + 1,600 ops, 0 violations, hashes equal |
| E3 Partition | Khoury | leader isolated, 5 writes sent to it, heal | 0 commits in the minority, entries overwritten, hashes equal, 0 violations |
| E4 f / f+1 failures | Khoury | kill 2 of 5, then 3, restart 1 | 0 lost writes, writes stop at f+1, resume |
| E6–E8 Jobs | Khoury | 2 workers killed, 1 paused past lease, leader killed | 600/600 exactly once, late result DUP |
| E10 Whole-cluster crash | local | all 3 nodes killed under load, restarted | 0 lost writes, logs recovered and identical |
| Chaos | local | 23 rounds, 334 random faults under load: partitions, heals, pauses; in the last 10 rounds also kill -9 + restart from disk | 0 violations, ≤ 1 leader per term, converge after heal |
| Unit tests | — | 112 checks, incl. a power-loss model for fsync ordering; 8 hand-made mutants of core rules | all pass; every mutant is caught |

**Bugs found by testing** (each fixed and covered by a test):
1. A leader that stepped down did not reset its election timer, so on heal the old leader started an election ~9 ms later and evicted the healthy new leader (found by the partition test).
2. The client retried RETRY on the same node; a leader cut off in a minority still believes it leads, so the client timed out forever (found while explaining the client path; confirmed by E3).
3. A follower restarted without persistence came back with an empty log, but the leader still had its old `matchIndex`; the "matchIndex only grows" check ignored its new, smaller successes, it never caught up, and with 3 of 5 nodes up the cluster stopped committing (found by E4).

## 7. What was not achieved / limitations
- **No log compaction (snapshots)** (a non-goal): the log file and the in-memory log grow without bound, and a restarted node replays the whole log; fine for the experiment sizes here (thousands of entries).
- **No real power-loss test:** crash tests use `kill -9` (process death), which keeps unsynced data in the page cache; fsync ordering is checked only by the unit-test model above, not by cutting power to a machine.
- **fsync under the Raft lock:** persistence happens while holding `mu` (it must finish before the reply), so a slow disk would also delay heartbeats; measured cost is small on the Khoury disks.
- **No timeout on a slow-but-alive peer** (`PeerClient`): a hung peer blocks one replication thread until it answers; "one RPC in flight per peer" bounds the damage to one thread.
- **E5 at 512 threads** may be limited by the client machine, not the cluster.
- Not built from the plan: `watch.sh` live view, a worker flag to drop COMPLETE replies (retries are covered by unit tests and the DUP path instead). E10 was run locally, not on Khoury.

## 8. Changes from the plan
- **Late results:** the plan said "first result wins" (accept a late COMPLETE if the job is not yet DONE). The implementation accepts COMPLETE only from the current lease holder; a late worker gets LOST while someone else holds the job and DUP once it is DONE. Reason: simpler to reason about (one owner at a time, close to fencing), and it costs only a re-run of jobs whose lease expired.
- `RENEW` became `HEARTBEAT`; the pending FIFO became "lowest id first" (an ordered map is deterministic on every node).
- One replicator thread per peer became one RPC thread at a time per peer (`in_flight`), plus immediate replication after Propose.
- E1 used 3 nodes × 30 kills (plan: 5 nodes); E6 used 600 jobs with scripted worker kills (plan: 1,000 jobs, a random kill every 5 s).
- Added beyond the plan: randomized chaos test (with kill + restart once S1 existed), mutation-checked unit tests, the asynchronous event log, fast `nextIndex` backoff.

## 9. Contributions and tools
Solo project.
- Written by me: the Raft rules (election and voting, AppendEntries handling with conflict-only truncation, commit rules, leader reply handling, AdvanceCommitIndex, applier, WaitApplied), the step-down timer fix, and the job state machine (`ApplyJob`).
- Written with an AI coding assistant (Claude Code) and reviewed by me: networking plumbing and messages, the client library and load generators, the worker and job tools, persistence (Storage), performance changes, test suites and fault-injection scripts, the Khoury launch and experiment scripts, plots, and a first draft of this report.
- Reused: socket code from my PA2/PA3. No third-party libraries besides the C++ standard library and Python 3 + matplotlib.
- AI as a mentor: whenever I got stuck (Raft corner cases, debugging failures found by the tests, reading the paper's rules), I used the AI assistant as a mentor to ask questions and check my understanding before writing the code myself.

## 10. What I learned
- Most bugs were not in the "normal path" but in **combinations of faults**: each of the three bugs needed a specific sequence (a leader returning after a partition; a restart after a long outage). Scripted experiments plus a randomized chaos test found them; reading the code had not.
- **Determinism is a design rule, not an implementation detail:** time, iteration order and retries all had to be pushed into the log (leader-stamped times, ordered maps, idempotent commands) so that every node computes the same state.
- **Measure before optimizing:** the 50 ms → 10 ms latency change came from one measurement showing p50 equal to the heartbeat interval.

## 11. How to set up, run and reproduce (Khoury Linux cluster)
Everything runs under your own Khoury account; nothing needs root. Requirements, all already installed on the Khoury machines: g++ ≥ 8 (C++17), make, bash, ssh, Python 3 (for the checkers). matplotlib is only needed to redraw the figures (step 6). The same steps are in `README.md`.

**Step 0 — one-time ssh setup.** The scripts start processes on 8 machines over ssh, so ssh between Khoury machines must work without a password. Your home directory is shared (NFS) by all Khoury machines, so one key is enough:
```
ssh <you>@login.khoury.northeastern.edu
ssh linux-080                       # any Khoury Linux machine; it drives the experiments
test -f ~/.ssh/id_ed25519 || ssh-keygen -t ed25519 -N "" -f ~/.ssh/id_ed25519
cat ~/.ssh/id_ed25519.pub >> ~/.ssh/authorized_keys
chmod 600 ~/.ssh/authorized_keys
```

**Step 1 — unpack under your home directory** (not /tmp: the other machines must see the same files):
```
cd ~
unzip RaftQueue_code.zip            # creates ~/cs6650-raft-kv
cd ~/cs6650-raft-kv
```

**Step 2 — build and run the unit tests.**
```
cd src
make                                # server, ctl, client, worker, jobctl; 0 warnings expected
make test                           # expect "112 passed, 0 failed" (uses AddressSanitizer)
cd ..
```

**Step 3 — check the machines.** The default hosts are nodes on linux-075 … linux-079 and clients/workers on linux-080 … linux-082 (`scripts/khoury/hosts.sh`).
```
scripts/khoury/kh.sh check          # every host must print ok-build (or ok-no-build before step 4)
```
If a machine is down or busy, pick others and export them before every later command, e.g.
`export KH_NODES="linux-071 linux-072 linux-073 linux-074 linux-079" KH_CLIENTS="linux-080 linux-081 linux-083"`.
Port 12000 must be free on the node machines (`KH_PORT=12100` to change it).

**Step 4 — write the cluster files and make sure every machine sees the build.**
```
scripts/khoury/kh.sh sync           # resolves host IPs -> cluster_khoury3.conf / cluster_khoury5.conf,
                                    # rebuilds, waits until all hosts see the binaries
                                    # expect: "build 0" and "sync: all hosts see the build"
```

**Step 5 — run the experiments** (from `~/cs6650-raft-kv` on the driver machine). Each script starts the cluster it needs, injects the faults, checks the results, stops everything, and prints a summary. Run times are approximate.

| Report section | Command | Time | Output / what to expect |
|---|---|---|---|
| E1 failover | `scripts/khoury/e1_failover.sh 30` | ~3 min | `results/e1_failover.csv`; prints min/median/p90/max and `terms with >1 leader: 0` |
| E3 partition | `scripts/khoury/e3_e4.sh e3` | ~1 min | `0 committed while isolated`, `0 violations`, `hashes: SAME` |
| E4 f / f+1 failures | `scripts/khoury/e3_e4.sh e4` | ~1 min | `results/e4_timeline.csv`, `e4_marks.csv`; a run of 0 ops/s after the 3rd kill, `failed ops: 0` |
| E5 throughput / latency | `scripts/khoury/e5_perf.sh 8` | ~4 min | `results/e5_perf.csv` (3 and 5 nodes, 1–512 threads) |
| E6–E8 jobs under failures | `scripts/khoury/jobs.sh timeline` | ~1 min | `results/jobs_timeline*.csv`; `exactly one OK: 600/600; twice: 0; never: 0`, one `DUP` |
| E9 jobs vs workers | `scripts/khoury/jobs.sh scale` | ~2 min | `results/e9_workers.csv` |
| Cost of persistence | `scripts/khoury/e10_perf.sh 8` | ~2 min | `results/persist_perf.csv` (fsync off vs on) |

If a script is interrupted, clean up with `scripts/khoury/kh.sh stop`. The scripts overwrite `results/*.csv`; the copies in the submission are the ones the report's numbers and figures come from. Throughput numbers depend on how busy the shared Khoury machines are.

**Step 6 — redraw the figures** (optional; the system Python 3.6 cannot install matplotlib, so use Python 3.11 in a virtual environment):
```
python3.11 -m venv ~/rq-venv
~/rq-venv/bin/pip install matplotlib
~/rq-venv/bin/python scripts/plots.py   # -> figures/*.png
```

**Step 7 — single-machine experiments** (run on any one Khoury machine; nodes on 127.0.0.1 ports 12000–12004; debug build with sanitizers, then the scripts rebuild the release binaries):
```
scripts/e10_local.sh                # E10: kill -9 all nodes under load, restart; 0 violations, same hashes
scripts/chaos_local.sh 10 20 1      # chaos: 10 rounds x 20 s of random faults; every round PASS
scripts/e3_local.sh                 # E3 locally
scripts/e4_local.sh                 # E4 locally (5 nodes)
scripts/jobs_local.sh 300 200 8 3   # E6-E8 locally
```
E2 (KV history check) by hand:
```
scripts/run_local.sh 3
./src/client cluster_local.conf 4 200 hist.jsonl     # 4 threads x 200 ops
python3 scripts/check_e2.py hist.jsonl                # expect violations=0
scripts/check_hashes.sh cluster_local.conf            # expect hashes: SAME
scripts/stop_all.sh
```
For the "leader killed mid-run" variant, start the client in the background with more ops, run `scripts/status.sh` to find the leader and `scripts/kill_node.sh <id>` to kill it, then run the same checks.

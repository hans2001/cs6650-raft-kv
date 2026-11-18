# CS6650 Project Plan Report — Raft-Backed Fault-Tolerant Job Scheduler

- **Project title:** RaftQueue: a fault-tolerant job scheduler for evaluation workloads, built on Raft
- **Team member:** Chak Sing Ho (solo)
- **Team #:** Project team 3

## 1. Overview
**Why this project.** During my internship at TikTok, I built an evaluation flywheel for an agent harness: worker lanes took evaluation jobs under leases, and fencing handled workers that crashed. It ran on a single machine, and RAM limited how many lanes we could run: each lane compiles TypeScript, runs static analysis and linting, and builds and exports an Effect House project, and all of these use a lot of memory. Under memory pressure, lanes became slow or crashed, and a slow lane could look dead even though it was still working. Spreading the lanes over several machines would relieve the memory limit, but then the job state must stay consistent across machines when nodes or workers crash or stall, which is the problem this project builds a solution for.

- Evaluation and batch-inference platforms (e.g., running thousands of LLM-agent eval tasks) all solve the same distributed problem: **hand many tasks to many workers that can crash, and record every result exactly once**.
- This project builds such a scheduler in two layers:
  1. **Raft-replicated key-value store** — the scheduler's state survives node crashes, and a new leader is elected automatically (PA3's primary-backup had a fixed primary).
  2. **Job layer on top of Raft** — workers lease jobs, renew leases with heartbeats, and report results; jobs from crashed workers are reassigned when their lease expires.
- Jobs are **simulated eval tasks** (run for a random duration, return a score). No real model or GPU is used; the focus is the distributed system.
- Written in C++, reusing the PA2/PA3 socket, marshalling and threading code; everything runs and is evaluated on the Khoury Linux cluster.

## 2. Goals
**Layer 1 — Raft KV (must have)**
- G1. Leader election: terms, `RequestVote`, randomized election timeouts, heartbeats; at most one leader per term.
- G2. Log replication: `AppendEntries`, majority commit, repair of lagging/conflicting follower logs, apply committed entries in order.
- G3. KV service: `Put` / `Get` through the leader; followers reply `NOT_LEADER` with a leader hint and the client retries.
- G4. Fault tolerance: with 2f+1 nodes, keeps working with up to f crashed nodes; no acknowledged write is lost.

**Layer 2 — Job scheduler (must have)**
- G5. `Submit(job)`, `Lease(worker_id) → job`, `Heartbeat(worker_id, job_id)`, `Complete(job_id, result)`; every operation is a command in the Raft log.
- G6. Lease expiry: a job whose lease is not renewed in time goes back to the pending queue and is given to another worker.
- G7. Exactly-once results: a job's result is recorded once, even if two workers finish it (old lease holder after expiry) or a worker retries `Complete` after a lost reply.

**Stretch:** S1. Persistence (`currentTerm`, `votedFor`, log on disk with `fsync`) so all nodes can crash and restart.

**Fallback:** if Layer 1 is not stable by Nov 22, Layer 2 is cut and the project ships as a Raft KV store.

**Non-goals:** real LLM inference / GPUs, log compaction / snapshots, membership changes, Byzantine faults, job priorities or dependencies.

## 3. Assumptions
- **Failures:** crash-stop for Raft nodes and workers (crash-recovery with S1). No Byzantine behavior. At most f of 2f+1 Raft nodes fail at the same time; any number of workers may fail.
- **Network:** asynchronous; messages may be delayed or lost (connection drops). No corruption.
- **Clocks:** not synchronized. Lease expiry is decided only by the Raft leader's clock, so no cross-machine clock comparison is needed; a slow worker may still finish after expiry, which G7 handles.
- **Membership:** static Raft cluster from a config file (`id host port` per line); workers can join at any time.
- **Users:** clients and workers are trusted processes inside the cluster (no authentication or access control); one operator runs the experiments.
- **Workload:** jobs are small (id, duration parameter, payload); results are a small score. Closed-loop clients submit jobs; 1–16 workers pull them.

## 4. Design
<figure><img src="figures/fig1_architecture.svg" alt="System architecture"><figcaption>Figure 1. System architecture and module interaction (3-node example). Clients and workers talk only to the leader; every request becomes a Raft log entry that is replicated to a majority before the state machine applies it.</figcaption></figure>

**Raft node state** (follows Figure 2 of the Raft paper)
- Persistent: `currentTerm`, `votedFor`, `log[]` (each entry = term + command).
- Volatile: `commitIndex`, `lastApplied`, role (follower / candidate / leader).
- Leader only: `nextIndex[]`, `matchIndex[]` per peer.

**Raft RPCs**
- `RequestVote(term, candidateId, lastLogIndex, lastLogTerm) → (term, voteGranted)` — one vote per term, only for a candidate whose log is at least as up to date.
- `AppendEntries(term, leaderId, prevLogIndex, prevLogTerm, entries[], leaderCommit) → (term, success)` — also the heartbeat.

**Replicated state machine** (applied in log order on every node)
- KV map (Layer 1).
- Job table: `job_id → {state: PENDING | LEASED | DONE, worker_id, lease_expiry, result}` and a FIFO of pending jobs (Layer 2).
- Commands: `PUT`, `SUBMIT`, `LEASE`, `RENEW`, `EXPIRE`, `COMPLETE`.

**Job flow**
1. Client → leader: `Submit(job)` → `SUBMIT` committed → job is `PENDING`.
2. Worker → leader: `Lease(worker_id)` → `LEASE` committed → job is `LEASED` with an expiry (e.g., now + 3 s).
3. Worker sends `Heartbeat` every 1 s → `RENEW` extends the expiry.
4. Leader's lease checker sees an expired lease → proposes `EXPIRE` → job is `PENDING` again.
5. Worker → leader: `Complete(job_id, result)` → `COMPLETE` is applied only if the job is not already `DONE` (exactly-once, G7); a duplicate returns OK without changing state. I chose "first result wins" over fencing (rejecting any result from an expired lease): the jobs have no side effects, so a slow worker's late result is still valid and saves re-running the job. If jobs wrote to external systems, fencing would be the safer choice.
- Workers find the leader the same way clients do (`NOT_LEADER` + hint); after a leader change, leases keep their committed expiry, and the new leader resumes the lease checker.
- Reads (`Get`, job status) are also appended to the log (simplest linearizable read).

<figure><img src="figures/fig2_job_lifecycle.svg" alt="Job lifecycle"><figcaption>Figure 2. Job lifecycle in the replicated job table. Each arrow is a Raft log command; a job changes state only after a majority commits that command.</figcaption></figure>

**Timing (initial values, tuned during evaluation):** Raft heartbeat 50 ms; election timeout random in [150, 300] ms; job lease 3 s; worker heartbeat 1 s.

**Threads**
- Listener + one handler thread per connection (reused from PA2/PA3).
- Timer thread: election timeout or Raft heartbeats.
- One replicator per peer on the leader.
- Applier thread: applies committed entries and wakes up waiting handlers.
- Lease checker (leader only).
- One mutex protects Raft state; no network I/O while holding it.

**Fault injection:** `kill -9` for nodes and workers; a per-node "blocked peers" list (set by a control command) that drops messages to simulate partitions without root access; a worker flag to drop its `Complete` reply (forces a retry).

## 5. Modules
Figure 1 shows how these modules interact at run time.

| Module | Responsibility |
|---|---|
| `Socket.*` | TCP connect/send/recv (reused from PA2) |
| `Message.*` | marshalling for Raft RPCs, client and worker requests/replies |
| `RaftNode.*` | Raft rules: election, replication, commit, step-down on higher term |
| `PeerClient.*` | outgoing connection to one peer, reconnect on failure |
| `StateMachine.*` | KV map + job table, `Apply(command)` |
| `LeaseChecker.*` | leader-only thread that proposes `EXPIRE` |
| `Storage.*` (S1) | append-only log file + metadata file, `fsync` before replying |
| `EventLog.*` | one JSON line per event (timestamp, node, event, term, job id) on every process; source of all plots and correctness checks |
| `Control.*` | `Status` (role, term, commitIndex, job counts) and `DumpLog` commands for monitoring, debugging and the demo |
| `ServerMain.cpp` | parse config, start threads |
| `ClientMain.cpp` | job submitter; records every operation (start, end, result) to a history file |
| `WorkerMain.cpp` | worker loop: lease → run simulated job → heartbeat → complete |
| `scripts/` | launch / kill / partition on the Khoury cluster, live status view (`watch.sh`), collect logs, Python analysis + plots |

## 6. Evaluation plan
All experiments run on the Khoury Linux cluster: one Raft node per machine (3 or 5 machines), workers and clients on other machines, launched over ssh by `scripts/`.

| # | Functionality | Experiment | Pass criterion / metric |
|---|---|---|---|
| E1 | Leader election (G1) | Start 5 nodes; kill the leader 30 times | A leader is elected every time; **at most one leader per term** (from node logs); failover time median / p99 |
| E2 | Replication + KV service (G2, G3) | Put/Get workload sent to random nodes (followers must redirect), then compare committed logs | Every request completes (followers reply `NOT_LEADER` + hint, ≤1 redirect while the leader is stable); every `Get` returns the latest acknowledged `Put`; committed log prefixes identical on all nodes (hash comparison) |
| E3 | Log repair (G2) | Partition the leader into a minority, send it writes, heal | Uncommitted entries overwritten; old leader steps down and catches up |
| E4 | Fault tolerance (G4) | Workload while killing f nodes (incl. leader); then f+1 | f failures: 0 lost acknowledged writes. f+1: writes stop, resume when a majority is back |
| E5 | Raft performance (G3) | 1–64 client threads, N = 3 vs 5 | Throughput (ops/s), latency median / p99 |
| E6 | Worker failure (G5, G6) | 1,000 jobs, 8 workers, kill a random worker every 5 s | All 1,000 jobs reach `DONE`; time from worker crash to job reassignment |
| E7 | Exactly-once (G7) | Drop `Complete` replies; let expired workers finish late | Every job has exactly one recorded result (0 duplicates, 0 missing) |
| E8 | Scheduler leader failure (G5 + G1) | Kill the Raft leader during E6's workload | No job lost or duplicated; job throughput dip and recovery time |
| E9 | Job throughput (G5) | 1 → 16 workers, fixed job duration | Jobs/s vs number of workers; where the leader becomes the bottleneck |
| E10 | Persistence (S1) | Kill all nodes mid-workload, restart | All committed KV writes (and jobs and results, if Layer 2 is built) still present |

## 7. Reproducibility on the Khoury Linux cluster
The final report and code will include line-by-line instructions, so these are planned from day one:
- `README.md`: install and compile from scratch on a Khoury machine (`git clone`, `make`; only g++ and the standard library, plus Python 3 for plots).
- `cluster.conf`: which Khoury machines and ports run the Raft nodes.
- `scripts/run_experiment.sh E<n>`: one command per experiment that starts nodes/workers/clients over ssh, runs the workload, injects faults, and collects logs.
- `scripts/analyze.py E<n>`: turns logs into the numbers and plots used in the report.
- Each experiment's exact command, parameters and expected output will be listed in the report.

## 8. Timeline
| Dates | Work | Done when |
|---|---|---|
| Nov 7 – Nov 10 | Study Raft (Module 7, paper Fig. 2); write this report; check ssh between Khoury machines | Report submitted |
| Nov 11 – Nov 14 | Messages, peer connections, leader election; event log, `Status`, launch scripts, `watch.sh` | E1 passes on 3 nodes on the cluster |
| Nov 15 – Nov 17 | Log replication, commit, KV, client redirect; `DumpLog`, kill/partition scripts; `analyze.py check` | E2–E4 pass |
| Nov 18 – Nov 22 | Buffer for Layer 1 bugs (debugging often takes 2× longer than planned) | **Go / no-go for Layer 2 on Nov 22** |
| Nov 20 – Nov 24 | Job layer: lease, heartbeat, expiry, exactly-once; worker program | E6, E7 pass |
| Nov 25 – Nov 26 | Thanksgiving, no work planned | — |
| Nov 27 – Dec 3 | E5, E8, E9 (+E10); plots; record demo; final report and README | Code + report submitted (due Dec 4) |
| Dec 4 – Dec 7 | Slides, voice-over, upload | Submitted (due Dec 7) |

Progress reports on Nov 16, 23 and 30 report which row was reached. If Layer 1 is late, the buffer absorbs it first, then Layer 2 is cut (see Fallback): working code with fewer features beats buggy code with more.

## 9. Tools and libraries
- C++17, g++, make, POSIX sockets, `std::thread` (same as PA2/PA3).
- Python 3 + matplotlib for analysis and plots only.
- No external Raft library; any third-party code will be listed in the final report.

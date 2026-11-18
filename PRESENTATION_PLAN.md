# RaftQueue — Presentation Plan (work backwards)

Due **Mon Dec 7, 23:59**: video + slides. Then online Q&A (questions Dec 8–10, answers Dec 11–14).
Required content (project overview slide 9): project goal · design and implementation · what was / wasn't achieved · evaluation · what you learned · (optional) demo.
Video length: **not stated in the slides — check Canvas/Piazza.** This plan assumes ~12 min; scale the sections proportionally.

## 1. Storyboard (what the viewer sees)

| # | Section | Time | On screen | Message to land |
|---|---|---|---|---|
| 1 | Problem & goal | 1 min | One slide: "1,000 eval jobs, 8 workers, any machine can die" + the two-layer picture | Why a scheduler needs consensus |
| 2 | Architecture | 2 min | Diagram: clients/workers → Raft leader → 4 followers; job state machine PENDING → LEASED → DONE | Two layers; every job operation is a Raft log entry |
| 3 | Raft in 3 ideas | 2 min | (a) election timeline with terms, (b) log replication + majority commit, (c) "only up-to-date logs win" — drawn with **our** node names and real log entries from a run | How safety is achieved; ties to Module 7 |
| 4 | Job layer | 1.5 min | Lease → heartbeat → expiry → reassign sequence diagram; the exactly-once check in `Apply(COMPLETE)` (3–5 lines of code) | The two tricky cases: crashed worker, late duplicate result |
| 5 | **Live demo** | 2 min | Recorded terminal: status view of 5 nodes + job counters. Kill the leader → new term/leader appears; kill 2 workers → jobs reassigned; counter ends at 1000/1000 DONE, 0 duplicates | It actually works on the Khoury cluster |
| 6 | Evaluation | 2.5 min | 4 plots + 1 table (below) | Numbers, not claims |
| 7 | Achieved / not achieved + lessons | 1 min | Checklist G1–G7, S1; 2–3 lessons (e.g., a real bug found by E3/E7) | Honest scope; what was learned |

## 2. Evidence each section needs → what must exist

| Section | Artifact | Produced by |
|---|---|---|
| 3a | Election timeline (term, role per node over time) | **Structured event logs** from every node + `analyze.py timeline` |
| 3b/c | A real log snapshot (index, term, command) on 5 nodes | **`DumpLog` control command** |
| 4 | Sequence of one job across two workers | Event logs (`LEASE`, `EXPIRE`, `COMPLETE` with job_id) |
| 5 | Live status view | **`Status` RPC** (role, term, commitIndex, job counts) + `scripts/watch.sh` that polls all nodes every 0.5 s |
| 5 | Kill / partition on demand | `scripts/kill.sh <node>`, `scripts/partition.sh` (blocked-peers command) |
| 6 | **Plot 1:** failover time CDF (E1) | E1 runs × 30 |
| 6 | **Plot 2:** jobs completed per second over time, with vertical lines at "worker killed" / "leader killed" (E6 + E8) — *the headline plot* | Client/worker event logs with timestamps |
| 6 | **Plot 3:** job throughput vs #workers 1→16 (E9) | E9 |
| 6 | **Plot 4:** Raft ops/s and p99 latency vs client threads, N=3 vs 5 (E5) | E5 |
| 6 | **Table:** correctness — lost writes, duplicate results, missing results across all fault runs (E2–E4, E7) | `analyze.py check` over history files |
| 7 | Goal checklist | Progress reports |

## 3. What this adds to the build (missing from the plan until now)

These are cheap if built early and painful if added in December:

1. **Structured event log on every process from day 1.** One JSON line per event: `{"t": <ms>, "node": "n2", "ev": "BECAME_LEADER", "term": 4, ...}`. Every plot and the correctness table come from these files. → *Week of Nov 9, with leader election.*
2. **`Status` and `DumpLog` control commands** on each node. → *Status with election (Nov 9–15); DumpLog with replication (Nov 16–22).*
3. **`scripts/watch.sh`** live status view (also the main debugging tool). → *Nov 9–15.*
4. **`scripts/kill.sh`, `scripts/partition.sh`** → *Nov 16–22 (needed by E3/E4 anyway).*
5. **`analyze.py`** with subcommands `timeline`, `failover`, `throughput`, `check`. → *Start with `check` on Nov 22 (go/no-go), the rest Nov 30 – Dec 3.*
6. **Demo recording** done while running final experiments, not on Dec 6. → *Dec 1–3.*

## 4. Recording workflow (Dec 1–7)

- **Dec 1–3:** record the demo once a clean run passes: OBS (or Zoom local recording), terminal font ≥ 16 pt, 3 panes: `watch.sh` · worker logs · a shell for kill commands. Keep 2 good takes.
- **Dec 4:** code + report submitted (the report's figures are reused in the slides).
- **Dec 5:** slides (≈ 12 slides, one per row of the storyboard plus 4 plot slides); draw the diagrams with real node names and values.
- **Dec 6:** record the voice-over slide by slide (re-record only the bad slide); splice the demo clip into section 5.
- **Dec 7:** watch it once end-to-end, upload video + slides before 23:59.

## 5. Q&A prep (Dec 8–14)

Likely questions — prepare 2–3 sentence answers with a number from the evaluation:
- Why Raft and not primary-backup / ZooKeeper?
- What happens if the leader's clock jumps or the lease is shorter than a network delay?
- Why does a worker's late `Complete` not create a duplicate?
- Why are reads also in the log; what would read-index save?
- Where is the bottleneck in Plot 3, and how would you scale further (sharding / multi-Raft)?
- What breaks with f+1 failures, and what did E4 show?

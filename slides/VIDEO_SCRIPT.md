# RaftQueue video script (target ≤ 9:00, hard limit 10:00)

How to use: read the **Say** text aloud, do the **Do** step. Rehearse once with a stopwatch, write the real time in the last column, then cut words from the slide that ran longest. Estimates use 130 words/min.

| # | Slide | Words | Estimate | Rehearsal 1 | Rehearsal 2 |
|---|---|---|---|---|---|
| 1 | Intro: problem + goals | 152 | 1:10 | | |
| 2 | Design: two layers | 188 | 1:27 | | |
| 3 | Assumptions | 91 | 0:42 | | |
| 4 | Demo slide, then TERMINAL | 210 | 2:12 (incl. ~35 s demo run) | | |
| 5 | Results 1: correctness under failures | 153 | 1:11 | | |
| 6 | Results 2: speed and its limits | 160 | 1:14 | | |
| 7 | Wrap-up | 148 | 1:08 | | |
| | **Total** | | **9:04** | | |

Before recording: `ssh linux-080`, `cd ~/cs6650-raft-kv`, `scripts/khoury/kh.sh check` (all ok-build), then type `scripts/khoury/demo.sh` without pressing Enter. Make the terminal font large (≥ 18 pt) and the window wide enough that the node table does not wrap.

## 1. Intro: problem + goals  (~1:10)

**Do:** Open the deck on slide 1. Screen recording on.

**Say:** Hi, I'm Chak Sing Ho, and this is RaftQueue. Evaluation platforms, for example ones that run thousands of LLM-agent tests, hand many jobs to many workers, and any machine can die. That causes three problems. A worker crashes mid-job, so the job never finishes: every worker holds a three-second lease that it renews every second, and an expired lease puts the job back in the queue. A slow worker comes back late, so one job could get two results: only the current lease holder may complete a job, and a late result is answered DUP. And the scheduler itself can die: so the job table is a Raft state machine on three or five nodes. My goals were the Raft basics, election, replication and a linearizable key-value store, tolerating f of 2f+1 failures, the job layer with leases and exactly-once results, and persistence as a stretch goal. All of them are met.

## 2. Design: two layers  (~1:27)

**Do:** Point at the top arrow row first, then left card (Layer 1), then right card (Layer 2).

**Say:** The design has two layers. Every request, from a worker, a client or the job tool, can go to any node and is redirected to the leader. The leader appends it to its log, it commits once a majority stores it, and then every node applies it in the same order. Layer one is Raft. Elections use a random timeout, replication truncates a follower's log only on a real conflict, an entry commits only when a majority has it and it is from the current term, and a client gets OK only if its entry is still there after it is applied; otherwise RETRY. Reads also go through the log, so they are linearizable. For persistence, nothing is acknowledged before it is on disk, and one fsync covers a whole ten-millisecond batch. Layer two is the job table. Each job is pending, leased or done. The key rule is determinism: apply never reads a clock, the leader writes its time into the command, so all five nodes compute the same table. And a result is accepted only from the current lease holder, so a late result is DUP.

## 3. Assumptions  (~0:42)

**Do:** Read the six card titles in order; stress the Jobs card.

**Say:** The design rests on a few assumptions. Nodes fail by crashing, never by lying. At most two of five can be down at once; with three down, writes stop instead of going wrong. The network can lose messages or partition. No safety rule uses a clock; clock skew only makes a job re-run a bit sooner or later. The most important one: a job may run twice, but only one result is ever accepted, so jobs must be safe to re-run, which is true for evaluation jobs. And workers are trusted.

## 4. Demo slide, then TERMINAL  (~2:12)

**Do:** Say the slide text, then Alt+Tab to the terminal on linux-080 and press Enter on scripts/khoury/demo.sh (already typed). Keep talking while it runs (~30 s). When RESULT prints, read the last block aloud, then Alt+Tab back to the deck.

**Say:** Now the demo. I switch to the terminal on linux-080 and run the demo script: six hundred jobs, eight workers on three machines, five Raft nodes on five more machines. The script injects four faults on a timer. At five seconds it kills two workers. At eight it pauses a third one, longer than its lease. At eleven it kills the Raft leader. At fifteen the paused worker wakes up. While it runs, watch the leader row move to another node and the done counter keep going. At the end it prints, for each worker, how many results were accepted, answered DUP or LOST, and the final check: all six hundred jobs accepted exactly once, and the late result answered DUP.

[While the demo runs] The top rows are the five Raft nodes: role, term and commit index. Below are the job counters. ... There, workers one and two are killed. ... Worker three is paused. ... Now the leader is killed: its row says DOWN, and a moment later another node says LEADER. ... [When it ends] Per worker: workers one and two stopped at sixteen jobs when they were killed. Worker three has one DUP: that is the late result after it woke up. And the final line: six hundred of six hundred jobs accepted exactly once, zero duplicates.

## 5. Results 1: correctness under failures  (~1:11)

**Do:** Back in the deck. Left plot first, then right plot, then the bottom strip.

**Say:** What did the demo show? This plot is the same scenario, measured. The height is jobs finished per second, and it follows the number of live workers, because each worker can do about five two-hundred-millisecond jobs a second. So a fault only removes that worker's share of capacity. Killing the leader does not show at all: a new leader is elected in about 170 milliseconds, and a worker only needs the leader at the start and end of a job. All six hundred jobs were accepted exactly once. On the right is the key-value store with five nodes. Killing two nodes barely matters, three of five is still a majority. Killing the third stops all writes for five seconds. That is the trade-off: without a majority Raft waits instead of answering wrong. On top of that, partitions, whole-cluster crashes and a chaos test with three hundred thirty-four random faults never broke the checks.

## 6. Results 2: speed and its limits  (~1:14)

**Do:** Left → middle → right plot, then the fsync row.

**Say:** Now speed. On the left, failover: thirty leader kills, median 171 milliseconds, about the rest of one election timeout plus one vote round. The tail, up to 379, is split votes, and during that time nothing can commit. In the middle, the key-value store. Throughput grows linearly up to 64 threads at a flat ten milliseconds, because everything proposed in one ten-millisecond tick goes out as one batch, and three or five nodes look the same because the leader only waits for a majority. The weakness is the single leader: every request, even a read, goes through it, so past about ten thousand operations per second it saturates, throughput falls to seven thousand and p99 latency climbs to 150 milliseconds. On the right, the job layer scales almost linearly to sixteen workers; the cost is two Raft round trips per job. And persistence: thanks to batching, fsync costs three percent below the peak and about fifteen percent at the peak.

## 7. Wrap-up  (~1:08)

**Do:** Four cards clockwise, then the course-concepts line. Stop recording.

**Say:** To wrap up. All seven goals and the persistence stretch goal are met on the Khoury cluster. What is not done: no log compaction, the single leader is the throughput ceiling, fsync runs under the Raft lock, and power loss is only tested with a model in the unit tests. The tests found three real bugs, and each needed a specific sequence of faults: a deposed leader that kept its old timer, a client that kept retrying a leader stuck in a minority, and a restarted follower that the leader ignored. What I learned: the bugs live in combinations of faults; determinism has to be designed in, by pushing time, order and retries into the log; and measuring first found the biggest win. The project combines the course ideas: a replicated state machine on Raft, leases, linearizable reads, and exactly-once results on top of at-least-once execution. Thank you.

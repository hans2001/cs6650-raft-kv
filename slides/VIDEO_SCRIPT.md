# RaftQueue video script (target ≤ 9:00, hard limit 10:00)

How to use: read the **Say** text aloud, do the **Do** step. Rehearse once with a stopwatch, write the real time in the last column, then cut words from the slide that ran longest. Estimates use 130 words/min.

| # | Slide | Words | Estimate | Rehearsal 1 | Rehearsal 2 |
|---|---|---|---|---|---|
| 1 | Intro: problem + goals | 158 | 1:13 | | |
| 2 | Design: two layers | 216 | 1:40 | | |
| 3 | Assumptions | 107 | 0:49 | | |
| 4 | Demo slide, then TERMINAL | 384 | 2:57 (slide + max(60 s run, live talk)) | | |
| 5 | Results 1: correctness under failures | 153 | 1:11 | | |
| 6 | Results 2: speed and its limits | 160 | 1:14 | | |
| 7 | Wrap-up | 148 | 1:08 | | |
| | **Total** | | **10:12** | | |

Before recording: `ssh linux-080`, `cd ~/cs6650-raft-kv`, `scripts/khoury/kh.sh check` (all ok-build), then type `scripts/khoury/demo.sh` without pressing Enter. Make the terminal font large (≥ 18 pt) and tall enough for about 30 lines, so the node table, the worker table and the fault lines all fit without scrolling.

## 1. Intro: problem + goals  (~1:13)

**Do:** Open the deck on slide 1. Screen recording on.

**Say:** Hi, I'm Hans. In this project I built a job queue that keeps working when machines fail.

Picture it: you submit jobs, workers grab a job, run it, and send back the result. Sounds simple. But machines fail, and that gives us three problems. A worker can crash in the middle of a job, so the job never finishes. A worker can be slow, come back late, and send a second result for a job someone else already did. And the machine running the queue can die, and take every job with it.

So here's what I built. At the bottom, Raft, which keeps the same log on five machines, even when some of them crash. On top of it, a key-value store where you always read the latest value, and the job queue, where every job gets done and gets exactly one result. Everything is saved to disk, so it survives a restart. And it all works.

## 2. Design: two layers  (~1:40)

**Do:** Point at the top arrow row first, then left card (Layer 1), then right card (Layer 2).

**Say:** So how do five machines keep one queue? With Raft. Each machine keeps its own copy of the same log, a list of commands. One machine is elected leader. Every request goes to the leader, which puts it in order and copies it to the others. Once a majority has it, it's committed. If the leader dies, the rest elect a new one. That's layer one.

Layer two is the job queue on top. Let's follow one job. A client submits it, and "submit job 1" goes into the log. A worker takes it: "worker 3 takes job 1" goes in. Every second, a heartbeat, "worker 3 is still alive", goes in. And at the end, "worker 3 finished job 1". So every step of every job is a line in the log, and every machine that replays it, even one that just restarted, gets the same job table.

Now the fixes. "Takes job 1" is a three-second lease, and each heartbeat renews it. A crashed worker stops sending heartbeats, so the lease runs out and the job goes back in the queue. A slow worker that comes back late no longer holds the job, so its result is rejected. And since the job table is in the log, a new leader already has every job.

## 3. Assumptions  (~0:49)

**Do:** Point at the four cards in order; slow down on the last one (a job may run twice).

**Say:** So when does this system work? First, we assume crash faults, not Byzantine ones: a machine can crash, but it never lies.

Second, Raft needs a majority to commit, so we can lose two of the five machines. Lose a third, and writes stop instead of going wrong. We pick consistency over availability. A network partition works the same way: only the majority side keeps going.

And last, since a slow worker's job can be redone, a job may run twice. So jobs must be safe to re-run: doing the same job twice should do no harm.

In the demo, I'll break the system within these limits.

## 4. Demo slide, then TERMINAL  (~2:57)

**Do:** Walk the four steps on the slide (predict), then Alt+Tab to the terminal on linux-080 and press Enter on scripts/khoury/demo.sh (already typed). Keep talking while it runs (~60 s incl. start-up). When RESULT prints, read the last block aloud, then Alt+Tab back to the deck.

**Say:** Now the demo, the most important part. The script starts five Raft nodes and eight workers on eight Khoury machines, submits nine hundred jobs, and then breaks things on a timer. Here's what it does, and what we expect to see.

At five seconds, it kills workers one and two. Each of them still holds a job, so three seconds later those leases should run out, and the jobs should go back in the queue for the others.

At twelve seconds, it pauses worker three, for longer than its three-second lease. So its lease should run out too, and someone else should take its job.

At twenty seconds, it kills the Raft leader. We expect a new leader in well under a second, and jobs to keep finishing.

At twenty-eight, worker three wakes up. It still thinks it owns its old job, so it sends the result. But that job was already done by someone else, so we expect it to be rejected as a duplicate.

Let's see if that's what really happens.

[Press Enter. While it starts:] At the top are the five Raft nodes. In the middle, the job counters. And at the bottom, one row per worker: is it running, which job it holds, how much time is left on its lease, and how many jobs it has finished. The t at the top is the same t as on the slide. Running workers stay near three seconds, because the heartbeat renews the lease every second. [t = 5] Workers one and two are killed. Look at their rows: they still hold their jobs, but the lease is counting down ... [about t = 8] and now they hold nothing. And look, their two jobs now show up under other workers. [t = 12] Worker three is paused. Same thing: its lease counts down ... [about t = 15] and its job moves to another worker. [t = 20] Now the leader is killed. Its row says DOWN ... and another node is LEADER, with the term up by one. The workers barely notice: done keeps going up. [t = 28] Worker three wakes up. It sends the result for its old job, and dup goes from zero to one: rejected, because someone else already finished it. [At the end] Workers one and two stopped when they were killed. Worker three has one DUP. And the last line: nine hundred of nine hundred jobs accepted exactly once, zero duplicates. Everything we predicted.

## 5. Results 1: correctness under failures  (~1:11)

**Do:** Back in the deck. Left plot first, then right plot, then the bottom strip.

**Say:** What did the demo show? This plot is the same scenario, measured. The height is jobs finished per second, and it follows the number of live workers, because each worker can do about five two-hundred-millisecond jobs a second. So a fault only removes that worker's share of capacity. Killing the leader does not show at all: a new leader is elected in about 170 milliseconds, and a worker only needs the leader at the start and end of a job. All six hundred jobs were accepted exactly once. On the right is the key-value store with five nodes. Killing two nodes barely matters, three of five is still a majority. Killing the third stops all writes for five seconds. That is the trade-off: without a majority Raft waits instead of answering wrong. On top of that, partitions, whole-cluster crashes and a chaos test with three hundred thirty-four random faults never broke the checks.

## 6. Results 2: speed and its limits  (~1:14)

**Do:** Left → middle → right plot, then the fsync row.

**Say:** Now speed. On the left, failover: thirty leader kills, median 171 milliseconds, about the rest of one election timeout plus one vote round. The tail, up to 379, is split votes, and during that time nothing can commit. In the middle, the key-value store. Throughput grows linearly up to 64 threads at a flat ten milliseconds, because everything proposed in one ten-millisecond tick goes out as one batch, and three or five nodes look the same because the leader only waits for a majority. The weakness is the single leader: every request, even a read, goes through it, so past about ten thousand operations per second it saturates, throughput falls to seven thousand and p99 latency climbs to 150 milliseconds. On the right, the job layer scales almost linearly to sixteen workers; the cost is two Raft round trips per job. And persistence: thanks to batching, fsync costs three percent below the peak and about fifteen percent at the peak.

## 7. Wrap-up  (~1:08)

**Do:** Four cards clockwise, then the course-concepts line. Stop recording.

**Say:** To wrap up. All seven goals and the persistence stretch goal are met on the Khoury cluster. What is not done: no log compaction, the single leader is the throughput ceiling, fsync runs under the Raft lock, and power loss is only tested with a model in the unit tests. The tests found three real bugs, and each needed a specific sequence of faults: a deposed leader that kept its old timer, a client that kept retrying a leader stuck in a minority, and a restarted follower that the leader ignored. What I learned: the bugs live in combinations of faults; determinism has to be designed in, by pushing time, order and retries into the log; and measuring first found the biggest win. The project combines the course ideas: a replicated state machine on Raft, leases, linearizable reads, and exactly-once results on top of at-least-once execution. Thank you.

# RaftQueue video script (target ≤ 9:00, hard limit 10:00)

How to use: read the **Say** text aloud, do the **Do** step. Rehearse once with a stopwatch, write the real time in the last column, then cut words from the slide that ran longest. Estimates use 130 words/min.

| # | Slide | Words | Estimate | Rehearsal 1 | Rehearsal 2 |
|---|---|---|---|---|---|
| 1 | Intro: problem + goals | 154 | 1:11 | | |
| 2 | Design: two layers | 207 | 1:36 | | |
| 3 | Assumptions | 107 | 0:49 | | |
| 4 | Demo slide, then TERMINAL | 213 | 1:40 (slide + max(60 s run, live talk)) | | |
| 5 | Results 1: correctness under failures | 162 | 1:15 | | |
| 6 | Results 2: speed and its limits | 199 | 1:32 | | |
| 7 | Wrap-up | 174 | 1:20 | | |
| | **Total** | | **9:23** | | |

Before recording: `ssh linux-080`, `cd ~/cs6650-raft-kv`, `scripts/khoury/kh.sh check` (all ok-build), then type `scripts/khoury/demo.sh` without pressing Enter. Make the terminal font large (≥ 18 pt) and tall enough for about 30 lines, so the node table, the worker table and the fault lines all fit without scrolling.

## 1. Intro: problem + goals  (~1:11)

**Do:** Open the deck on slide 1. Screen recording on.

**Say:** Hi, I'm Hans. In this project I built a job queue that keeps working when machines fail.

Picture it: you submit jobs, workers grab a job, run it, and send back the result. Sounds simple. But machines fail, and that gives us three problems. A worker can crash in the middle of a job, so the job never finishes. A worker can be slow, come back late, and send a second result for a job someone else already did. And the machine running the queue can die, and take every job with it.

So here's what I built. At the bottom, Raft, which keeps the same log on five machines, even when some of them crash. On top of it, a key-value store where you always read the latest value, and the job queue, where every job gets done and gets exactly one result. Everything is saved to disk, so it survives a restart.

## 2. Design: two layers  (~1:36)

**Do:** Point at the top arrow row first, then left card (Layer 1), then right card (Layer 2).

**Say:** So how do five machines keep one queue? With Raft. Each machine keeps its own copy of the same log, a list of commands. One machine is elected leader. Every request goes to the leader, which orders it and copies it to the others. Once a majority has it, it's committed. If the leader dies, the rest elect a new one. That's layer one.

Layer two is the job queue on top. Let's follow one job. A client submits it: "submit job 1" goes into the log. A worker takes it: "worker 3 takes job 1". Every second, a heartbeat: "worker 3 is still alive". And at the end: "worker 3 finished job 1". So every step of a job is a line in the log, and every machine that replays it, even after a restart, gets the same job table.

Now the fixes. "Takes job 1" is a three-second lease, and each heartbeat renews it. A crashed worker stops sending heartbeats, so the lease runs out and the job goes back in the queue. A slow worker that comes back late no longer holds the job, so its result is rejected. And since the job table is in the log, a new leader has every job.

## 3. Assumptions  (~0:49)

**Do:** Point at the four cards in order; slow down on the last one (a job may run twice).

**Say:** So when does this system work? First, we assume crash faults, not Byzantine ones: a machine can crash, but it never lies.

Second, Raft needs a majority to commit, so we can lose two of the five machines. Lose a third, and writes stop instead of going wrong. We pick consistency over availability. A network partition works the same way: only the majority side keeps going.

And last, since a slow worker's job can be redone, a job may run twice. So jobs must be safe to re-run: doing the same job twice should do no harm.

In the demo, I'll break the system within these limits.

## 4. Demo slide, then TERMINAL  (~1:40)

**Do:** Walk the four steps on the slide (predict), then Alt+Tab to the terminal on linux-080 and press Enter on scripts/khoury/demo.sh (already typed). Keep talking while it runs (~60 s incl. start-up). When RESULT prints, read the last block aloud, then Alt+Tab back to the deck.

**Say:** Now the demo. The script runs five Raft nodes and eight workers on eight machines, submits nine hundred jobs, and breaks things on a timer.

At five seconds, it kills workers one and two: their leases should run out, and their jobs go to other workers. At twelve, it pauses worker three: same thing. At twenty, it kills the leader: we expect a new leader in under a second. At twenty-eight, worker three wakes up and sends a late result, which should be rejected.

Let's see.

[Press Enter. While it starts:] Top: the five Raft nodes. Middle: the job counters. Bottom: one row per worker, with the job it holds and its lease time left. The t up here is the t on the slide. [t = 5] Workers one and two are killed. They still hold their jobs, and the lease is counting down ... [about t = 8] now they hold nothing, and their jobs show up under other workers. [t = 12] Worker three is paused. Its lease counts down ... [about t = 15] and its job moves too. [t = 20] The leader is killed. Its row says DOWN ... and another node is LEADER, term up by one. Done keeps going up. [t = 28] Worker three wakes up, and dup goes to one: its late result was rejected. [At the end] And the last line: nine hundred of nine hundred jobs accepted exactly once. Everything we predicted.

## 5. Results 1: correctness under failures  (~1:15)

**Do:** Back in the deck. Left plot (top line, then bottom line), then right plot.

**Say:** Here's the same demo as a plot, with the faults at the same times. This is experiment E6 to E8 from the report, with one change: in the report the faults were only about two seconds apart, so their effects overlap. For the video I spaced them out, so you can see each one. The results agree. Top: jobs finished per second. Bottom: how many jobs are held.

The message: a fault only costs that worker's share of the capacity. Eight workers give about twenty-six jobs a second, six give twenty, five give sixteen. Right after the kill, the bottom line stays at eight for three seconds: the dead workers still hold their leases. Killing the leader causes a short dip, then it's back. And all nine hundred jobs got exactly one result.

On the right, the key-value store. Kill two of five nodes, and almost nothing happens. Kill a third, and writes stop until one comes back, because there's no majority.

## 6. Results 2: speed and its limits  (~1:32)

**Do:** Left → middle → right plot, then point at the fsync row.

**Say:** Now, how fast is it, and where does it stop?

The left plot is failover. I killed the leader thirty times. The x-axis is the time until a new leader appeared, the y-axis is the fraction of runs done by then. The blue band is the election timeout: how long a follower waits before it runs for leader. Most runs end inside it, with a median of 171 milliseconds. So failover time is set by the timeout we chose. The slow tail is split votes.

The middle is the key-value store as more clients send requests at once: throughput on the left, latency of the slowest one percent on the right. Up to 64 clients, latency stays flat at ten milliseconds and throughput grows in a straight line, because the leader batches everything from the same ten milliseconds. Then throughput stops at about ten thousand a second, and latency shoots up: requests are waiting in line at the one leader. That's the main limit of this design.

On the right, the job queue gets over 80 percent of perfect scaling. The gap is the two trips through Raft each job needs: one to take it, one to finish it.

## 7. Wrap-up  (~1:20)

**Do:** Achieved → not achieved → learned. Stop recording.

**Say:** To wrap up. The goal was a job queue that keeps working when machines fail, and every goal was fulfilled on the Khoury cluster, including saving to disk. The system can lose a worker, have a slow worker, or even lose the leader, and every job still gets exactly one result.

What's not done: there's no log compaction, and the single leader limits throughput.

What I learned: the hard bugs only show up when faults combine. For example, I cut off the leader, the others elected a new one, and then I reconnected it. The old leader stepped down but didn't reset its election timer, which had run out long ago. So nine milliseconds later, it started an election and knocked out the new leader.

And the key design idea was to put everything into the log, even time. If each machine read its own clock to decide whether a lease ran out, they could disagree. So the leader writes the time into the log, and every machine computes the same answer.

Thank you.

# RaftQueue video script (target ≤ 9:00, hard limit 10:00)

How to use: read the **Say** text aloud, do the **Do** step. Rehearse once with a stopwatch, write the real time in the last column, then cut words from the slide that ran longest. Estimates use 130 words/min.

| # | Slide | Words | Estimate | Rehearsal 1 | Rehearsal 2 |
|---|---|---|---|---|---|
| 1 | Intro: problem + goals | 158 | 1:13 | | |
| 2 | Design: two layers | 216 | 1:40 | | |
| 3 | Assumptions | 107 | 0:49 | | |
| 4 | Demo slide, then TERMINAL | 246 | 1:55 (slide + max(60 s run, live talk)) | | |
| 5 | Results 1: correctness under failures | 161 | 1:14 | | |
| 6 | Results 2: speed and its limits | 292 | 2:15 | | |
| 7 | Wrap-up | 258 | 1:59 | | |
| | **Total** | | **11:05** | | |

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

## 4. Demo slide, then TERMINAL  (~1:55)

**Do:** Walk the four steps on the slide (predict), then Alt+Tab to the terminal on linux-080 and press Enter on scripts/khoury/demo.sh (already typed). Keep talking while it runs (~60 s incl. start-up). When RESULT prints, read the last block aloud, then Alt+Tab back to the deck.

**Say:** Now the demo, the key part. The script runs five Raft nodes and eight workers on eight machines, submits nine hundred jobs, and then breaks things on a timer. Here's what we expect.

At five seconds, it kills workers one and two. Their leases should run out three seconds later, and their jobs go to other workers.

At twelve, it pauses worker three. Same thing: its lease runs out, and someone else takes its job.

At twenty, it kills the leader. We expect a new leader in under a second, and jobs keep finishing.

At twenty-eight, worker three wakes up and sends a result for a job someone else already finished. We expect it to be rejected.

Let's see.

[Press Enter. While it starts:] Top: the five Raft nodes. Middle: the job counters. Bottom: one row per worker, with the job it holds and its lease time left. The t up here is the t on the slide. [t = 5] Workers one and two are killed. They still hold their jobs, and the lease is counting down ... [about t = 8] now they hold nothing, and their jobs show up under other workers. [t = 12] Worker three is paused. Its lease counts down ... [about t = 15] and its job moves too. [t = 20] The leader is killed. Its row says DOWN ... and another node is LEADER, term up by one. Done keeps going up. [t = 28] Worker three wakes up, and dup goes to one: its late result was rejected. [At the end] And the last line: nine hundred of nine hundred jobs accepted exactly once. Everything we predicted.

## 5. Results 1: correctness under failures  (~1:14)

**Do:** Back in the deck. Left plot (top line, then bottom line), then right plot.

**Say:** Here's the same demo as a plot, with the faults at the same times. The top is jobs finished per second, the bottom is how many jobs are held.

The message: a fault only costs that worker's share of the capacity. Each worker does about three jobs a second, so eight workers give about twenty-six, six give twenty, and five give sixteen. And look at the bottom line right after the kill: it stays at eight for three seconds, because the dead workers still hold their leases until they run out. Killing the leader causes a short dip, and then it's back. And all nine hundred jobs got exactly one result.

On the right is the key-value store, and this is the boundary from the assumptions slide. Kill two of five nodes, and almost nothing happens. Kill a third, and writes stop for five seconds, because there's no majority. Restart one, and it's back, and no read ever returned old data.

## 6. Results 2: speed and its limits  (~2:15)

**Do:** Left → middle → right plot, then point at the fsync row.

**Say:** Now, how fast is it, and where does it stop?

The left plot is failover. I killed the leader thirty times and measured how long until a new leader appeared. The x-axis is that time, and the y-axis is the fraction of runs that were done by then. The blue band is the election timeout, 150 to 300 milliseconds: how long a follower waits without hearing from the leader before it runs for leader. Most runs end inside that band, with a median of 171 milliseconds. So the failover time is set by the timeout we chose. The few slower runs are split votes, where two nodes ran at the same time and had to try again.

The middle is the key-value store under load: more and more clients send requests at the same time. The left half is throughput, the right half is the latency of the slowest one percent. Up to 64 clients, latency stays flat at about ten milliseconds and throughput grows in a straight line, because the leader sends everything from the same ten milliseconds as one batch. After that, throughput stops at about ten thousand a second, and latency shoots up: requests are just waiting in line at the one leader. That's the main limit of this design. Three and five nodes look the same, because the leader only waits for a majority.

On the right, the job queue. The dashed line is perfect scaling. We get over 80 percent of it, and the gap is the two trips through Raft that each job needs, one to take it and one to finish it.

And the table: saving to disk costs about three percent, and fifteen at the peak, because one disk write covers a whole batch.

## 7. Wrap-up  (~1:59)

**Do:** Achieved → not achieved → learned. Stop recording.

**Say:** To wrap up. The goal was a job queue that keeps working when machines fail. I built it in two layers: Raft underneath, so five machines agree on one log, and the job queue on top of it, where every step of a job is a command in that log, and a worker only borrows a job through a short lease. Every goal was fulfilled on the Khoury cluster, including saving to disk. So the system can lose a worker, have a slow worker, or even lose the leader, and every job still gets exactly one result.

What's not done: there's no log compaction, so the log grows forever, and the single leader limits throughput.

What I learned: the hard bugs only show up when faults combine. My tests found three. For example, I cut the network so the old leader was alone, the others elected a new leader, and then I reconnected it. The old leader stepped down, but it forgot to reset its election timer, which had run out long ago. So nine milliseconds later, it started an election and knocked out the healthy new leader. Neither fault alone shows this bug, only the cut plus the reconnect.

And the key design idea was to put everything into the log, even time. Every machine replays the same log, so if each machine read its own clock to decide whether a lease ran out, two machines could disagree. Instead, the leader writes the time into the log line, so every machine computes the same answer.

Thank you.

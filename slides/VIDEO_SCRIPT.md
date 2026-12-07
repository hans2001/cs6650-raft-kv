# RaftQueue video script (target ≤ 9:00, hard limit 10:00)

How to use: read the **Say** text aloud, do the **Do** step. Rehearse once with a stopwatch, write the real time in the last column, then cut words from the slide that ran longest. Estimates use 130 words/min.

| # | Slide | Words | Estimate | Rehearsal 1 | Rehearsal 2 |
|---|---|---|---|---|---|
| 1 | Intro: problem + goals | 188 | 1:27 | | |
| 2 | Design: two layers | 274 | 2:06 | | |
| 3 | Assumptions | 103 | 0:48 | | |
| 4 | Demo slide, then TERMINAL | 269 | 2:04 (slide + max(60 s run, live talk)) | | |
| 5 | Results 1: correctness under failures | 142 | 1:06 | | |
| 6 | Results 2: speed and its limits | 144 | 1:06 | | |
| 7 | Wrap-up | 141 | 1:05 | | |
| | **Total** | | **9:42** | | |

Before recording: `ssh linux-080`, `cd ~/cs6650-raft-kv`, `scripts/khoury/kh.sh check` (all ok-build), then type `scripts/khoury/demo.sh` without pressing Enter. Make the terminal font large (≥ 18 pt) and tall enough for about 30 lines, so the node table, the worker table and the fault lines all fit without scrolling.

## 1. Intro: problem + goals  (~1:27)

**Do:** Open the deck on slide 1. Screen recording on.

**Say:** Hi, I'm Hans. In my previous internship, I worked on agent evaluation, where every test has to be run many times. So we want to spread the jobs over many machines. And so in this project, I built a job queue that keeps working even when machines fail.

So let's picture it. You submit a job, a worker grabs the job, runs it, and sends back the result, right? Sounds simple. But machines always fail, and that gives us three problems. Well, the first one is, a worker can crash in the middle of a job, so the job never finishes, right? Secondly, a worker can be slow, come back late, and send a second result for a job someone else already did. And third, the machine running the queue can die, and take every job with it.

So here's what I built. At the bottom, Raft, which keeps the same log on five machines. On top of that, the job queue, where every job gets done and gets exactly one result, plus a small key-value store. And everything is saved to disk, so it survives a restart.

## 2. Design: two layers  (~2:06)

**Do:** Point at the top arrow row first, then left card (Layer 1), then right card (Layer 2).

**Say:** So how do five machines keep one queue? With Raft. Every machine keeps a copy of the same log, which is just a list of commands. The leader puts requests in order and copies them to the others, and once a majority has one, it's committed. If the leader dies, the rest elect a new one. That's layer one.

Now layer two, the job queue on top. And the key idea is: every step of a job is just a command in that log. Let's follow an example. The client submits a job, and "submit job 1" goes into the log. A worker takes it, and "worker 3 takes job 1" goes in as well. Every second, the worker sends a heartbeat, "worker 3 is still alive". And at the end, "worker 3 finished job 1". So if a machine restarts, it just reads the log again, and it knows exactly who holds which job.

So how does this fix the three problems? Worker 3 doesn't own job 1 forever. It just borrows it for three seconds. That's called a lease, and every heartbeat renews it. If the worker crashes, the heartbeats stop, the lease runs out, and the job goes back in the queue. If a slow worker comes back late, it doesn't hold the job anymore, so its result is rejected. And since the job list is in the log, and every machine has the log, a new leader already knows every job.

And who decides when three seconds is up? Not each machine's own clock, because they could disagree. The leader writes the time into the log, so every machine agrees.

## 3. Assumptions  (~0:48)

**Do:** Point at the four cards in order; slow down on the last one (a job may run twice).

**Say:** So when does this system actually work? Here's the scope. First, crash faults, not Byzantine faults. So a machine can crash, but it never lies. Second, Raft needs a majority, so we can lose two of the five machines. If we lose a third, writes stop, instead of going wrong. So we pick consistency over availability, and a network partition works the same way: only the majority side keeps going. And last, a slow worker's job gets redone, so a job may run twice, which means jobs must be safe to re-run.

And in the demo, I'll break the system within those limits.

## 4. Demo slide, then TERMINAL  (~2:04)

**Do:** Walk the four steps on the slide (predict), then Alt+Tab to the terminal on linux-080 and press Enter on scripts/khoury/demo.sh (already typed). Keep talking while it runs (~60 s incl. start-up). When RESULT prints, read the last block aloud, then Alt+Tab back to the deck.

**Say:** So before the demo, let's see what the script does. It runs five Raft nodes and eight workers on eight machines, submits nine hundred jobs, and then breaks things on a timer. So here's what we expect.

At five seconds, we kill workers one and two. Their leases should run out, and their jobs go to other workers, right? At twelve, we pause worker three, same thing. At twenty, we kill the leader, and we expect a new leader in under a second. And at twenty-eight, worker three wakes up and sends a late result, and it should be rejected, just like we designed.

So let's see if that actually happens.

[Press Enter. While it starts:] So at the top here, you can see the five Raft nodes. In the middle, the job counters. And at the bottom, one row per worker, with the job it holds and its lease time left. And the t up here is the same t as on the slide. [t = 5] OK, workers one and two are now killed. They still hold their jobs, and you can see the lease counting down ... [about t = 8] and now they hold nothing, and their jobs show up under other workers. [t = 12] Worker three is paused. Its lease counts down ... [about t = 15] and its job moves too. [t = 20] Now the leader is killed. Its row says DOWN, and another node is now the leader, with the term up by one. And done keeps going up. [t = 28] Worker three wakes up, and dup goes to one. That means its late result was rejected. [At the end] And the last line: nine hundred out of nine hundred jobs, accepted exactly once. So that's everything we predicted.

## 5. Results 1: correctness under failures  (~1:06)

**Do:** Back in the deck. Left plot (top line, then bottom line), then right plot.

**Say:** This is the demo you just saw, as a plot. It's E6 to E8 in the report, but there the faults were two seconds apart, so here I spaced them out. The top line is jobs finished per second, and the bottom is jobs being held. And the message is: each fault only takes away that worker's share, from twenty-six jobs a second down to twenty, then sixteen. The leader kill is just a short dip. And all nine hundred jobs still got exactly one result.

The right plot is the key-value store, requests per second while we kill nodes. We kill the leader and one more, and it keeps going, because three of five is still a majority. We kill a third, and writes stop. We restart one node, and it's back. So it can stop, but it never goes wrong.

## 6. Results 2: speed and its limits  (~1:06)

**Do:** Left → middle → right plot. One message per plot.

**Say:** So how fast is it, and where does it stop? Three plots, one message each.

On the left, how long a failover takes. We killed the leader thirty times, and the median is 171 milliseconds, inside the blue band, which is the election timeout. So the failover time is just the timeout we chose.

In the middle, what happens as more clients send requests at once. Up to 64 clients, throughput grows and latency stays flat. After that, throughput stops at about ten thousand a second, and latency shoots up, because every request waits in line at the one leader. That's the main limit of this design.

On the right, adding workers to the job queue. We get over 80 percent of perfect scaling. The gap is because each job needs two trips through Raft: one to take it, and one to finish it.

## 7. Wrap-up  (~1:05)

**Do:** Achieved → not achieved → learned. Stop recording.

**Say:** So to wrap up. Everything we set out to do works, on eight Khoury machines, and it survives a full restart. The system can lose a worker, have a slow worker, or even lose the leader, and every job still gets exactly one result.

What's not done: there's no log compaction, so the log grows forever, and the single leader limits throughput.

What I learned: bugs hide where faults combine. For example, I cut off the leader, the others elected a new one, and then I reconnected it. The old leader stepped down, but it didn't reset its election timer, so right away it started an election and knocked out the new leader. The fix was just to reset the timer.

And the big lesson: put everything into the log, even time. Then every machine computes the same answer.

Thank you.

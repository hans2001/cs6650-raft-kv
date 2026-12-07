# RaftQueue video script (target ≤ 9:00, hard limit 10:00)

How to use: read the **Say** text aloud, do the **Do** step. Rehearse once with a stopwatch, write the real time in the last column, then cut words from the slide that ran longest. Estimates use 130 words/min. Marks: / = short breath, // = full stop and pause, **bold** = stress that word.

| # | Slide | Words | Estimate | Rehearsal 1 | Rehearsal 2 |
|---|---|---|---|---|---|
| 1 | Intro: problem + goals | 162 | 1:15 | | |
| 2 | Design: two layers | 238 | 1:50 | | |
| 3 | Assumptions | 115 | 0:53 | | |
| 4 | Demo slide, then TERMINAL | 254 | 1:57 (slide + max(60 s run, live talk)) | | |
| 5 | Results 1: correctness under failures | 157 | 1:12 | | |
| 6 | Results 2: speed and its limits | 214 | 1:39 | | |
| 7 | Wrap-up | 180 | 1:23 | | |
| | **Total** | | **10:09** | | |

Before recording: `ssh linux-080`, `cd ~/cs6650-raft-kv`, `scripts/khoury/kh.sh check` (all ok-build), then type `scripts/khoury/demo.sh` without pressing Enter. Make the terminal font large (≥ 18 pt) and tall enough for about 30 lines, so the node table, the worker table and the fault lines all fit without scrolling.

## 1. Intro: problem + goals  (~1:15)

**Do:** Open the deck on slide 1. Screen recording on.

**Say:** Hi, I'm Hans. // So in this project, I built a job queue that **keeps working** when machines fail.

So picture it: / you submit jobs, / workers grab a job, run it, / and send back the result. // Sounds simple, right? / But machines **fail**, / and that gives us three problems. // First, a worker can **crash** in the middle of a job, / so the job never finishes. // Second, a worker can be **slow**: / it comes back late, / and sends a second result for a job someone else already did. // And third, the machine running the queue can **die**, / and take every job with it.

So here's what I built. // At the bottom, **Raft**, / which keeps the same log on five machines, / even when some of them crash. // On top of it, / a key-value store where you always read the **latest** value, / and the job queue, / where every job gets done / and gets **exactly one** result. // And everything is saved to disk, / so it survives a restart.

## 2. Design: two layers  (~1:50)

**Do:** Point at the top arrow row first, then left card (Layer 1), then right card (Layer 2).

**Say:** So how do five machines keep **one** queue? // With Raft. // Basically, each machine keeps its own copy of the same log, / which is just a list of commands. // One machine is elected **leader**. / Every request goes to the leader, / the leader puts it in order, / and copies it to the others. // Once a **majority** has it, / it's committed. // And if the leader dies, / the rest just elect a new one. // That's layer one.

So layer two is basically the job queue that sits on top. // Let's follow one example. // A client submits a job, / and "submit job 1" goes into the log. // Then a worker takes it: / "worker 3 takes job 1" goes in as well. // Every second, the worker sends a heartbeat, / "worker 3 is still alive". // And at the end, / "worker 3 finished job 1". // So every step of a job is just **a line in the log**. / And every machine that replays it / ends up with the **same** job table.

Now, how does this fix our three problems? // "Takes job 1" is actually a **three-second lease**, / and every heartbeat renews it. // If the worker crashes, / the heartbeats stop, / the lease runs out, / and the job goes back in the queue. // If a slow worker comes back late, / it doesn't hold the job anymore, / so its result is **rejected**. // And since the whole job table is in the log, / a new leader already has every job.

## 3. Assumptions  (~0:53)

**Do:** Point at the four cards in order; slow down on the last one (a job may run twice).

**Say:** So when does this system actually work? // First, we assume crash faults, / not **Byzantine** faults. / So a machine can crash, / but it never lies.

Second, Raft needs a **majority** to commit, / so we can lose two of the five machines. // If we lose a third one, / writes just **stop**, / instead of going wrong. // So we pick **consistency** over availability. // And a network partition works the same way: / only the majority side keeps going.

And last, / since a slow worker's job can be redone, / a job may run **twice**. // So jobs must be safe to re-run: / doing the same job twice should do no harm.

And in the demo, / I'll break the system **within** these limits.

## 4. Demo slide, then TERMINAL  (~1:57)

**Do:** Walk the four steps on the slide (predict), then Alt+Tab to the terminal on linux-080 and press Enter on scripts/khoury/demo.sh (already typed). Keep talking while it runs (~60 s incl. start-up). When RESULT prints, read the last block aloud, then Alt+Tab back to the deck.

**Say:** So now the demo, / which is the key part. // The script runs five Raft nodes and eight workers on eight machines, / submits nine hundred jobs, / and then breaks things on a timer. // So here's what we expect.

At five seconds, / we kill workers one and two. / Their leases should run out, / and their jobs go to other workers. // At twelve, / we pause worker three. / Same thing. // At twenty, / we kill the **leader**. / We expect a new leader in under a second. // And at twenty-eight, / worker three wakes up and sends a late result, / which should be **rejected**.

So let's see if that's actually what happens.

[Press Enter. While it starts:] So at the top, / the five Raft nodes. / In the middle, / the job counters. / And at the bottom, / one row per worker, / with the job it holds and its lease time left. // And the t up here / is the same t as on the slide. [t = 5] OK, / workers one and two are killed. / They still hold their jobs, / and you can see the lease **counting down** ... [about t = 8] and now they hold nothing, / and their jobs show up under **other** workers. [t = 12] Worker three is paused. / Its lease counts down ... [about t = 15] and its job moves too. [t = 20] Now the leader is killed. / Its row says DOWN ... / and another node is LEADER, / with the term up by one. / And done keeps going up. [t = 28] Worker three wakes up, / and dup goes to **one**: / its late result was rejected. [At the end] And the last line: / nine hundred out of nine hundred jobs, / accepted **exactly once**. // So that's everything we predicted.

## 5. Results 1: correctness under failures  (~1:12)

**Do:** Back in the deck. Left plot (top line, then bottom line), then right plot.

**Say:** So here's the same demo as a plot, / with the faults at the same times. // This is E6 to E8 from the report, / but there the faults were only two seconds apart, / so I spaced them out for the video. / The results agree.

On the top, jobs finished per second. / On the bottom, how many jobs are held.

So the message is: / a fault only costs **that worker's share** of the capacity. // Eight workers give about twenty-six jobs a second, / six give twenty, / five give sixteen. // And right after the kill, / the bottom line stays at **eight** for three seconds, / because the dead workers still hold their leases. // Killing the leader causes a short dip, / and then it's back. // And all nine hundred jobs got **exactly one** result.

On the right, the key-value store. // Kill two of five nodes, / and almost nothing happens. // Kill a third, / and writes **stop** until one comes back, / because there's no majority.

## 6. Results 2: speed and its limits  (~1:39)

**Do:** Left → middle → right plot, then point at the fsync row.

**Say:** So, / how fast is it, / and where does it stop?

The left plot is failover. // I killed the leader thirty times. / The x-axis is the time until a new leader appeared, / and the y-axis is the fraction of runs done by then. // The blue band is the election timeout, / basically how long a follower waits before it runs for leader. // Most runs end inside it, / with a median of **171** milliseconds. // So the failover time is really set by the **timeout** we chose. / And the slow tail is split votes.

The middle is the key-value store, / as more and more clients send requests at once. / Throughput on the left, / and the latency of the slowest one percent on the right. // Up to 64 clients, / latency stays **flat** at about ten milliseconds, / and throughput grows in a straight line, / because the leader batches everything from the same ten milliseconds. // After that, / throughput stops at about **ten thousand** a second, / and latency shoots up. / Requests are basically waiting in line at the **one** leader. // And that's the main limit of this design.

On the right, the job queue gets over 80 percent of perfect scaling. // The gap is the **two** trips through Raft that each job needs: / one to take it, / and one to finish it.

## 7. Wrap-up  (~1:23)

**Do:** Achieved → not achieved → learned. Stop recording.

**Say:** So to wrap up. // The goal was a job queue that keeps working when machines fail, / and every goal was fulfilled on the Khoury cluster, / including saving to disk. // So the system can lose a worker, / have a slow worker, / or even lose the **leader**, / and every job still gets **exactly one** result.

What's not done: / there's no log compaction, / and the single leader limits throughput.

And what I learned: / the hard bugs only show up when faults **combine**. // For example, / I cut off the leader, / the others elected a new one, / and then I reconnected it. // The old leader stepped down, / but it didn't reset its election timer, / which had run out a long time ago. // So nine milliseconds later, / it started an election / and knocked out the new leader.

And the key design idea / was to put **everything** into the log, / even time. // If each machine read its own clock / to decide whether a lease ran out, / they could disagree. // So the leader writes the time into the log, / and every machine computes the **same** answer.

// Thank you.

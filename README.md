# RaftQueue

A Raft-replicated state machine (KV store + fault-tolerant job scheduler) in C++17.
CS6650 final project. Report: `FINAL_REPORT.md` / `.pdf`; design notes and test history: `DEV_NOTES.md`.

## Build (Linux: Khoury machines or WSL)
Needs only g++ (C++17), make, and Python 3 (+ matplotlib for plots).

```
cd src
make                      # server, ctl, client, worker, jobctl
make test                 # 92 unit checks (ASan + UBSan)
make test SAN=address     # on Khoury (no libubsan installed there)
```

## Run a local cluster
```
scripts/run_local.sh 3                                   # nodes on 127.0.0.1:12000-12002, logs in logs/
scripts/status.sh                                        # role / term / leader / commit per node
./src/client cluster_local.conf 4 200 hist.jsonl         # KV load: 4 threads x 200 ops
python3 scripts/check_e2.py hist.jsonl                   # no stale or invented reads
scripts/check_hashes.sh cluster_local.conf               # committed logs identical
./src/jobctl cluster_local.conf submit 100 200           # 100 jobs of 200 ms
./src/worker cluster_local.conf 1 w1.jsonl 30 &          # a worker (id 1, 30 s)
./src/jobctl cluster_local.conf stats
scripts/kill_node.sh 0;  scripts/partition.sh cluster_local.conf 0;  scripts/heal.sh cluster_local.conf
scripts/stop_all.sh
```

## Experiments
Local (debug build, sanitizers on):

| Script | What |
|---|---|
| `scripts/e3_local.sh` | E3: isolate the leader, write to it, heal |
| `scripts/e4_local.sh` | E4: 5 nodes, kill 2 / 3 under load, restart one |
| `scripts/jobs_local.sh [jobs] [ms] [workers] [nodes]` | E6–E8: kill workers, late duplicate, kill leader |
| `scripts/chaos_local.sh [rounds] [secs] [seed]` | random partitions / heals / pauses under load |

Khoury cluster (driven from a laptop over `ssh -J khoury-login`; nodes on linux-075…079,
clients and workers on linux-080…082; see `scripts/khoury/kh.sh` for the host list):

```
scripts/khoury/kh.sh sync                 # copy the tree to ~/cs6650-raft-kv on Khoury and build
scripts/khoury/e1_failover.sh 30          # -> results/e1_failover.csv
scripts/khoury/e5_perf.sh 8               # -> results/e5_perf.csv
scripts/khoury/jobs.sh timeline           # -> results/jobs_timeline*.csv
scripts/khoury/jobs.sh scale              # -> results/e9_workers.csv
scripts/khoury/e3_e4.sh e3 ; scripts/khoury/e3_e4.sh e4   # -> results/e4_*.csv
python scripts/plots.py                   # -> figures/*.png
python build_pdf.py FINAL_REPORT          # -> FINAL_REPORT.pdf
```

## Layout
`src/` C++ sources · `tests/` unit tests · `scripts/` experiments, checkers, plots ·
`results/` experiment data (CSV) · `figures/` plots · `SPEC.md` step-by-step module spec.

# RaftQueue

A Raft-replicated state machine (KV store + fault-tolerant job scheduler) in C++17.
CS6650 final project. The final report is submitted separately as a PDF; design notes and test history: `DEV_NOTES.md`.
The full step-by-step guide to re-run every experiment on the Khoury cluster is section 11 of the report;
the same commands are below.

## 0. One-time setup on Khoury (password-less ssh between Khoury machines)
The experiment scripts start processes on 8 machines over ssh. The home directory is NFS-shared,
so one key in your own `authorized_keys` is enough:
```
ssh <you>@login.khoury.northeastern.edu
ssh linux-080                        # any Khoury Linux machine; it drives the experiments
test -f ~/.ssh/id_ed25519 || ssh-keygen -t ed25519 -N "" -f ~/.ssh/id_ed25519
cat ~/.ssh/id_ed25519.pub >> ~/.ssh/authorized_keys
chmod 600 ~/.ssh/authorized_keys
```

## 1. Unpack and build (from scratch)
Needs only g++ ≥ 8 (C++17), make, bash and Python 3, all installed on Khoury.
Unpack under your home directory (not /tmp), so every Khoury machine sees the same build:
```
cd ~
unzip RaftQueue_code.zip             # creates ~/cs6650-raft-kv
cd ~/cs6650-raft-kv/src
make                                 # server, ctl, client, worker, jobctl (0 warnings)
make test                            # 112 unit checks: expect "112 passed, 0 failed"
cd ..
```
`make test` / `make debug` use AddressSanitizer + UBSan where available, AddressSanitizer only on
Khoury (no libubsan there); force with `SAN=address`.

## 2. Distributed experiments on the Khoury cluster
Hosts (edit `scripts/khoury/hosts.sh` or export the variables): Raft nodes on `KH_NODES`
(default linux-075 … linux-079, node i on the i-th host), clients and workers on `KH_CLIENTS`
(default linux-080 … linux-082). Run everything from `~/cs6650-raft-kv` on a Khoury machine.
```
scripts/khoury/kh.sh check           # ssh works to all 8 hosts
scripts/khoury/kh.sh sync            # resolve IPs -> cluster_khoury{3,5}.conf, build, wait for NFS
scripts/khoury/e1_failover.sh 30     # E1   -> results/e1_failover.csv
scripts/khoury/e3_e4.sh e3           # E3   partition: 0 commits in the minority, hashes SAME
scripts/khoury/e3_e4.sh e4           # E4   -> results/e4_timeline.csv, e4_marks.csv
scripts/khoury/e5_perf.sh 8          # E5   -> results/e5_perf.csv
scripts/khoury/jobs.sh timeline      # E6-E8 -> results/jobs_timeline*.csv (600/600 exactly once)
scripts/khoury/jobs.sh scale         # E9   -> results/e9_workers.csv
scripts/khoury/e10_perf.sh 8         # fsync cost -> results/persist_perf.csv
scripts/khoury/kh.sh stop            # clean up after an interrupted run
```
Example with other machines: `export KH_NODES="linux-071 linux-072 linux-073 linux-074 linux-079" KH_CLIENTS="linux-080 linux-081 linux-083"`,
then `kh.sh sync` again. Other port: `KH_PORT=12100`.
Driving the cluster from a laptop instead: `KH_JUMP=khoury-login KH_USER=<you>` (an ssh jump host alias;
`sync` then copies the tree to `~/cs6650-raft-kv` on Khoury).

Figures (system Python 3.6 on Khoury cannot install matplotlib; use 3.11 in a venv):
```
python3.11 -m venv ~/rq-venv && ~/rq-venv/bin/pip install matplotlib
~/rq-venv/bin/python scripts/plots.py         # -> figures/*.png
```

## 3. Single-machine runs (any Linux machine, nodes on 127.0.0.1:12000-12004)
```
scripts/run_local.sh 3                                   # nodes on 127.0.0.1:12000-12002, logs in logs/
scripts/status.sh                                        # role / term / leader / commit per node
./src/client cluster_local.conf 4 200 hist.jsonl         # KV load: 4 threads x 200 ops
python3 scripts/check_e2.py hist.jsonl                   # E2: no stale or invented reads
scripts/check_hashes.sh cluster_local.conf               # committed logs identical
./src/jobctl cluster_local.conf submit 100 200           # 100 jobs of 200 ms
./src/worker cluster_local.conf 1 w1.jsonl 30 &          # a worker (id 1, 30 s)
./src/jobctl cluster_local.conf stats
scripts/kill_node.sh 0;  scripts/partition.sh cluster_local.conf 0;  scripts/heal.sh cluster_local.conf
scripts/stop_all.sh
```

| Script (debug build, sanitizers on) | What |
|---|---|
| `scripts/e10_local.sh` | E10: kill -9 all nodes under load, restart from disk |
| `scripts/e3_local.sh` | E3: isolate the leader, write to it, heal |
| `scripts/e4_local.sh` | E4: 5 nodes, kill 2 / 3 under load, restart one |
| `scripts/jobs_local.sh [jobs] [ms] [workers] [nodes]` | E6–E8: kill workers, late duplicate, kill leader |
| `scripts/chaos_local.sh [rounds] [secs] [seed]` | random partitions / heals / pauses / kill + restart under load |

## Layout
`src/` C++ sources · `tests/` unit tests · `scripts/` experiments, checkers, plots (`scripts/khoury/` for the cluster) ·
`results/` experiment data (CSV) used in the report · `figures/` plots · `SPEC.md` step-by-step module spec.

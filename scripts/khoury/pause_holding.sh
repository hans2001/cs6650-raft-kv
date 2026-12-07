#!/usr/bin/env bash
# Pause a worker (SIGSTOP) only while the cluster says it holds a job, so that on resume it
# really has a late result to report. A bare SIGSTOP can land in the short gap between two
# jobs (~10% of the time with 300 ms jobs); then the worker holds nothing and no DUP appears.
# Runs ON the worker's host:  scripts/khoury/pause_holding.sh <wdir> <cluster.conf> <worker_id>
cd "$(dirname "$0")/../.."
WDIR=$1; C=$2; K=$3; P=$(cat "$WDIR/worker_$K.pid")
holds() { timeout 2 ./src/jobctl "$C" workers 2>/dev/null | grep -qE "(^| )w$K=[0-9]"; }
for _ in $(seq 1 40); do
    if holds; then
        kill -STOP "$P"; sleep 0.15
        holds && exit 0          # still holds it while frozen: done
        kill -CONT "$P"          # it finished that job just before the stop: try again
    fi
    sleep 0.02
done
kill -STOP "$P"                  # give up on the check; plain pause

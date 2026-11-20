#!/usr/bin/env python3
"""Figures for the report and slides from results/*.csv -> figures/*.png.
    python scripts/plots.py
Palette: dataviz reference categorical slots 1-2 (validated: CVD dE 24.7, contrast >= 3:1).
"""
import csv
import os

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
RES, FIG = os.path.join(ROOT, "results"), os.path.join(ROOT, "figures")
BLUE, ORANGE = "#2a78d6", "#eb6834"
INK, INK2, GRID, SURF = "#0b0b0b", "#52514e", "#e4e3df", "#fcfcfb"

plt.rcParams.update({
    "figure.facecolor": SURF, "axes.facecolor": SURF, "savefig.facecolor": SURF,
    "axes.edgecolor": GRID, "axes.labelcolor": INK2, "text.color": INK,
    "xtick.color": INK2, "ytick.color": INK2, "axes.grid": True, "grid.color": GRID,
    "grid.linewidth": 0.8, "axes.spines.top": False, "axes.spines.right": False,
    "font.size": 11, "axes.titlesize": 13, "axes.titleweight": "bold", "axes.titlelocation": "left",
    "lines.linewidth": 2, "lines.markersize": 7,
})


def rows(name):
    with open(os.path.join(RES, name)) as f:
        return list(csv.DictReader(f))


def save(fig, name):
    os.makedirs(FIG, exist_ok=True)
    fig.tight_layout()
    fig.savefig(os.path.join(FIG, name), dpi=200)
    plt.close(fig)
    print("wrote figures/" + name)


def marks(ax, events, ymax):
    for i, (sec, label) in enumerate(events):
        ax.axvline(sec, color=INK2, linewidth=1, linestyle="--")
        ax.text(sec + 0.15, ymax * (0.97 - 0.09 * (i % 2)), label, color=INK2, fontsize=9, va="top")


def e1():
    fo = sorted(int(r["failover_ms"]) for r in rows("e1_failover.csv"))
    n = len(fo)
    fig, ax = plt.subplots(figsize=(6.4, 3.8))
    ax.step(fo, [(i + 1) / n for i in range(n)], where="post", color=BLUE)
    ax.axvspan(150, 300, color=BLUE, alpha=0.08, linewidth=0)
    ax.text(225, 0.08, "election timeout\n150-300 ms", ha="center", color=INK2, fontsize=9)
    med = fo[n // 2]
    ax.annotate(f"median {med} ms", (med, 0.5), (med + 60, 0.42), color=INK, fontsize=10,
                arrowprops=dict(arrowstyle="-", color=INK2, linewidth=1))
    ax.set_xlabel("time from kill -9 leader to new leader (ms)")
    ax.set_ylabel("fraction of runs")
    ax.set_ylim(0, 1.02)
    ax.set_title(f"E1: leader failover, {n} runs, 3 nodes on Khoury")
    save(fig, "e1_failover_cdf.png")


def e5():
    data = rows("e5_perf.csv")
    fig, (a1, a2) = plt.subplots(1, 2, figsize=(10, 3.8))
    for n, color, mk in (("3", BLUE, "o"), ("5", ORANGE, "s")):
        pts = [r for r in data if r["nodes"] == n]
        th = [int(r["threads"]) for r in pts]
        a1.plot(th, [float(r["throughput"]) / 1000 for r in pts], marker=mk, color=color, label=f"{n} nodes")
        a2.plot(th, [float(r["p99_ms"]) for r in pts], marker=mk, color=color, label=f"{n} nodes")
    ticks = [1, 4, 16, 64, 256]
    for a in (a1, a2):
        a.set_xscale("log", base=2)
        a.set_xticks(ticks)
        a.set_xticklabels([str(t) for t in ticks])
        a.set_xlabel("client threads (log scale)")
        a.legend(frameon=False)
    a1.set_ylabel("ops/s (thousands)")
    a1.set_title("E5: KV throughput")
    a2.set_ylabel("p99 latency (ms)")
    a2.set_title("E5: KV p99 latency")
    save(fig, "e5_throughput_latency.png")


def timeline(csv_name, marks_name, ycol, title, ylabel, out):
    data = rows(csv_name)
    ev = [(float(r["second"]), r["event"]) for r in rows(marks_name)]
    x = [int(r["second"]) for r in data]
    y = [int(r[ycol]) for r in data]
    fig, ax = plt.subplots(figsize=(9, 3.8))
    ax.bar([v + 0.5 for v in x], y, width=0.85, color=BLUE)
    marks(ax, ev, max(y) * 1.25)
    ax.set_ylim(0, max(y) * 1.3)
    ax.set_xlabel("time (s)")
    ax.set_ylabel(ylabel)
    ax.set_title(title)
    save(fig, out)


def e9():
    data = rows("e9_workers.csv")
    w = [int(r["workers"]) for r in data]
    fig, ax = plt.subplots(figsize=(6.4, 3.8))
    ax.plot(w, [float(r["ideal_jobs_per_s"]) for r in data], color=INK2, linewidth=1, linestyle="--")
    ax.plot(w, [float(r["jobs_per_s"]) for r in data], marker="o", color=BLUE)
    ax.text(w[-1], float(data[-1]["ideal_jobs_per_s"]), " ideal (100 ms jobs)", color=INK2, fontsize=9, va="center")
    ax.text(w[-1], float(data[-1]["jobs_per_s"]), f" measured {float(data[-1]['jobs_per_s']):.0f}/s", color=INK, fontsize=9, va="top")
    ax.set_xticks(w)
    ax.set_xlim(0, 21)
    ax.set_ylim(0, 175)
    ax.set_xlabel("workers")
    ax.set_ylabel("jobs completed per second")
    ax.set_title("E9: job throughput vs workers (3 nodes)")
    save(fig, "e9_workers.png")


if __name__ == "__main__":
    e1()
    e5()
    timeline("jobs_timeline.csv", "jobs_timeline_marks.csv", "jobs_done",
             "E6-E8: jobs completed per second (600 jobs, 8 workers, 5 nodes)", "jobs / s", "jobs_timeline.png")
    timeline("e4_timeline.csv", "e4_marks.csv", "ops_done",
             "E4: KV ops per second while nodes fail (5 nodes)", "ops / s", "e4_timeline.png")
    e9()

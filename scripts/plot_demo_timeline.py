"""Plot one recorded run of scripts/khoury/demo.sh (its screen output) as a timeline.

    python scripts/plot_demo_timeline.py results/demo_run.txt figures/demo_timeline.png

Top panel: jobs finished per second (from the `done` counter, 2 s sliding window).
Bottom panel: how many jobs are LEASED (= workers actually holding a job).
Grey lines: the four faults, at the times the script printed for them."""
import re
import sys

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

src, out = sys.argv[1], sys.argv[2]
txt = open(src, encoding="utf-8", errors="replace").read()

pts = []
for frame in txt.split("RaftQueue live demo")[1:]:
    t = re.search(r"t =\s*([\d.]+) s", frame)
    j = re.search(r"jobs: pending=\d+ leased=(\d+) done=(\d+) dup=(\d+)", frame)
    if t and j:
        pts.append((float(t.group(1)), int(j.group(1)), int(j.group(2))))
pts.sort()

events = {}
for m in re.finditer(r">>> t=([\d.]+)s\s+(kill -9 workers 1 and 2|pause worker 3|kill -9 the Raft leader|resume worker 3)", txt):
    events.setdefault(m.group(2), float(m.group(1)))
labels = {"kill -9 workers 1 and 2": "kill w1,2", "pause worker 3": "pause w3",
          "kill -9 the Raft leader": "kill leader", "resume worker 3": "resume w3"}

# jobs/s: done over a 2 s window ending at each sample
ts, rate = [], []
for i, (t, _, d) in enumerate(pts):
    k = i
    while k > 0 and t - pts[k - 1][0] <= 2.0:
        k -= 1
    if t - pts[k][0] >= 1.0:
        ts.append(t)
        rate.append((d - pts[k][2]) / (t - pts[k][0]))

INK, MUTED, BLUE, GRID = "#1d2433", "#6b7280", "#2563c9", "#e5e7eb"
plt.rcParams.update({"font.family": "DejaVu Sans", "font.size": 17, "axes.edgecolor": GRID,
                     "axes.labelcolor": INK, "xtick.color": MUTED, "ytick.color": MUTED})
fig, (a1, a2) = plt.subplots(2, 1, figsize=(10, 4.3), sharex=True, gridspec_kw={"height_ratios": [2.2, 1]})
a1.plot(ts, rate, color=BLUE, lw=2.2)
a1.set_ylabel("jobs finished / s")
a1.set_ylim(0, max(rate) * 1.25)
a2.step([p[0] for p in pts], [p[1] for p in pts], where="post", color=BLUE, lw=2)
a2.set_ylabel("jobs leased")
a2.set_ylim(0, 9.5)
a2.set_yticks([0, 4, 8])
a2.set_xlabel("t (s since the demo started)")
for ax in (a1, a2):
    ax.grid(axis="y", color=GRID, lw=1)
    ax.spines[["top", "right"]].set_visible(False)
    for name, t in events.items():
        ax.axvline(t, color=MUTED, lw=1.2, ls=(0, (4, 3)))
for name, t in events.items():
    a1.text(t + 0.25, a1.get_ylim()[1] * 0.97, labels[name], color=INK, fontsize=16, va="top")
a1.set_xlim(0, pts[-1][0] + 0.5)
fig.tight_layout()
fig.savefig(out, dpi=160)
print("points", len(pts), "events", events)

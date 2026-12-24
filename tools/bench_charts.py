import os

import numpy as np

from bench_data import ROOT
from bench_metrics import load_jsonl
from bench_runs import OUT, PRIMARY, RUNS, performance, summaries

os.environ.setdefault("MPLCONFIGDIR", str((OUT / "matplotlib-cache").resolve()))

COLORS = {"exact": "#187163", "static": "#2d62a4", "adaptive": "#a4621e", "hnswlib": "#794c83", "rank241": "#187163"}


def charts(report, entries, table):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    plt.rcParams.update({"svg.fonttype": "none", "svg.hashsalt": "rank241-report-v1", "font.family": "DejaVu Sans",
                         "axes.spines.top": False, "axes.spines.right": False, "axes.grid": True,
                         "grid.alpha": .18, "figure.facecolor": "#fffdf7", "axes.facecolor": "#fffdf7"})
    fig, axes = plt.subplots(2, 2, figsize=(10, 7.5), layout="constrained")
    for col, preset in enumerate(PRIMARY):
        values = [row for row in table if row["preset"] == preset]
        main = axes[0, col]
        for plan in ("exact", "static", "adaptive"):
            main.scatter([row[plan]["p95_ns"] / 1e6 for row in values], [row[plan]["mean_recall"] for row in values],
                         color=COLORS[plan], label=plan)
        main.set(title=f"{preset} · {PRIMARY[preset]} (n={values[0]['static']['n'][0]:,}/pass)",
                 xlabel="Median pass p95 (ms)", ylabel="Mean recall@10")
        main.legend(fontsize=8)
        baseline = axes[1, col]
        cell = next(row for row in entries if row["preset"] == preset and row["seed"] == 241)
        for owner, name in (("native", "rank241"), ("hnswlib", "hnswlib")):
            path = RUNS / cell[owner]
            points = [performance(summaries(path, f"graph-ef{ef}", "unfiltered")) for ef in (10, 20, 40, 80, 160, 320)]
            baseline.plot([point["p95_ns"] / 1e6 for point in points],
                          [point["mean_recall"] for point in points], "o-", color=COLORS[name], label=name)
        baseline.set(title=f"{preset} · unfiltered at seed 241 (n={points[0]['n'][0]:,}/pass)",
                     xlabel="Median pass p95 (ms)", ylabel="Mean recall@10")
        baseline.legend(fontsize=8)
    fig.suptitle("Quality and latency on held-out queries")
    fig.text(.01, .002, "Single-thread native Release · three shuffled passes · make report", fontsize=8)
    fig.savefig(report / "quality-latency.svg", metadata={"Date": None})
    plt.close(fig)

    fig, ax = plt.subplots(figsize=(8, 4.6), layout="constrained")
    for preset, primary in PRIMARY.items():
        records = load_jsonl(ROOT / preset / "gold-test.jsonl")
        ranks = sorted(row["slices"][primary]["depth"] for row in records if row["slices"][primary]["depth"] is not None)
        ax.step(ranks, np.arange(1, len(ranks) + 1) / len(ranks), where="post", label=f"{preset} {primary} · n={len(ranks):,}")
    ax.set(title="Exact global depth needed for ten eligible hits", xlabel="Rank of tenth eligible record",
           ylabel="Fraction of held-out queries", xscale="log")
    ax.legend()
    fig.text(.01, .003, "Exact NumPy oracle · nearest-rank depths · make report", fontsize=8)
    fig.savefig(report / "depth-cdf.svg", metadata={"Date": None})
    plt.close(fig)

    fig, ax = plt.subplots(figsize=(8, 4.8), layout="constrained")
    slices = []
    for preset in PRIMARY:
        entry = next(row for row in entries if row["preset"] == preset and row["seed"] == 241)
        slices.append(summaries(RUNS / entry["native"], "graph_post", PRIMARY[preset])[0])
    x = np.arange(len(slices))
    for i, key in enumerate(("cutoff_losses", "graph_misses", "approximate_recoveries")):
        ax.bar(x + (i - 1) * .24, [int(row[key]) / (10 * int(row["n"])) * 100 for row in slices],
               width=.24, label=key.replace("_", " "))
    ax.set_xticks(x, [f"{preset} {PRIMARY[preset]} · n={row['n']}" for preset, row in zip(PRIMARY, slices, strict=True)])
    ax.set(title="Missing targets and approximate recoveries", ylabel="Percent of exact top-10 targets")
    ax.legend(fontsize=8)
    fig.text(.01, .003, "Fixed graph plan · seed 241 · pass 0 · make report", fontsize=8)
    fig.savefig(report / "miss-breakdown.svg", metadata={"Date": None})
    plt.close(fig)

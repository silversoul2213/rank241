import csv
import json
import subprocess
import sys
from pathlib import Path

import numpy as np

from synthetic import digest

DATA = Path("data/smoke")
OUT = Path("artifacts/phase-03")
BREADTHS = [10, 20, 40, 80, 160, 320]


def run(cli, destination, variant="diverse"):
    subprocess.run([
        cli, "graph-smoke", "--dim", "32", "--input", str(DATA / "base.jsonl"),
        "--queries", str(DATA / "test.jsonl"), "--out", str(destination), "--variant", variant
    ], check=True)
    graph = json.loads((destination / "graph.json").read_text())
    rows = [json.loads(line) for line in (destination / "unfiltered.jsonl").read_text().splitlines()]
    return graph, rows


def oracle():
    base = np.load(DATA / "base.npy", allow_pickle=False).astype(np.float64)
    queries = np.load(DATA / "test.npy", allow_pickle=False).astype(np.float64)
    assert base.shape == (5000, 32) and queries.shape == (100, 32)
    row_ids = np.arange(len(base))
    truth = {}
    for index, query in enumerate(queries):
        distances = np.zeros(len(base))
        for column in range(base.shape[1]):
            delta = base[:, column] - query[column]
            distances += delta * delta
        best = np.lexsort((row_ids, distances))[:10]
        truth[f"smoke-test-{index:04}"] = [{"id": int(i), "distance": distances[i]} for i in best]
    return truth


def validate(graph, rows, truth, variant):
    assert graph["seed"] == 241 and graph["m"] == 16 and graph["ef_construction"] == 128
    assert graph["row_slots"] == 5000 and len(graph["levels"]) == 5000
    assert max(graph["levels"]) == graph["top_layer"] > 0
    assert graph["levels"][graph["entry"]] == graph["top_layer"]
    assert graph["reachable_slots"] == graph["reachable_live"] <= graph["row_slots"]
    assert graph["diversify"] == (variant == "diverse")
    assert len(rows) == 100 * len(BREADTHS)
    seen = set()
    grouped = {breadth: [] for breadth in BREADTHS}
    for row in rows:
        exact = truth[row["query_id"]]
        observed = [hit["id"] for hit in row["observed"]]
        assert len(observed) == len(set(observed)) == 10
        assert all(0 <= i < graph["row_slots"] for i in observed)
        assert row["exact"] == exact, (row["query_id"], row["exact"], exact)
        assert row["overlap"] == len(set(observed).intersection(hit["id"] for hit in exact))
        assert 0 < row["distinct_scored_slots"] <= row["distance_evaluations"]
        assert row["expanded_nodes"] > 0 and row["edges_examined"] > 0
        key = row["query_id"], row["ef_search"]
        assert key not in seen
        seen.add(key)
        grouped[row["ef_search"]].append(row)
    curve = []
    for breadth, points in grouped.items():
        assert len(points) == len(truth)
        n = len(points)
        curve.append({
            "variant": variant, "ef_search": breadth, "queries": n,
            "exact_hits": 10 * n, "overlap": sum(point["overlap"] for point in points),
            "mean_recall_at_10": sum(point["overlap"] for point in points) / (10 * n),
            "mean_distance_evaluations": sum(point["distance_evaluations"] for point in points) / n,
        })
    return curve


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    manifest = json.loads((DATA / "manifest.json").read_text())
    for file, expected in manifest["sha256"].items():
        assert digest(DATA / file) == expected, file
    cli = sys.argv[1]
    truth = oracle()
    graph, rows = run(cli, OUT / "diverse")
    assert (graph, rows) == run(cli, OUT / "repeat"), "same-build graph replay changed"
    nearest, nearest_rows = run(cli, OUT / "nearest", "nearest")
    assert graph["levels"] == nearest["levels"]
    assert graph["fingerprint"] != nearest["fingerprint"]
    curve = validate(graph, rows, truth, "diverse") + validate(nearest, nearest_rows, truth, "nearest")
    with (OUT / "recall-curve.csv").open("w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=list(curve[0]))
        writer.writeheader()
        writer.writerows(curve)
    cases = {
        "first_success": next((row for row in rows if row["overlap"] == 10), None),
        "first_miss": next((row for row in rows if row["overlap"] < 10), None),
    }
    (OUT / "observed-cases.json").write_text(json.dumps(cases, indent=2) + "\n", encoding="utf-8")
    print(f"Same-build fingerprint {graph['fingerprint']}. Directed base-layer reachability {graph['reachable_live']}/5000.")
    for point in curve:
        print(f"{point['variant']:7} ef={point['ef_search']:3} recall={point['mean_recall_at_10']:.3f} "
              f"distance evaluations={point['mean_distance_evaluations']:.1f}")
    point160 = next(point for point in curve if point["variant"] == "diverse" and point["ef_search"] == 160)
    assert point160["mean_recall_at_10"] >= 0.95, "Investigate graph quality at ef_search=160"


if __name__ == "__main__":
    main()

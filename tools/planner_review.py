"""Pair the frozen primary rows and replay policy work outside the timing harness."""

import argparse
import csv
import itertools
import json
import statistics
import subprocess
import tempfile
from collections import Counter, defaultdict
from pathlib import Path

import numpy as np

from bench_data import ROOT, checked
from bench_metrics import load_jsonl
from bench_runs import PRIMARY, SEEDS
from synthetic import digest

PLANS = ("exact_filtered", "static", "adaptive")
WORK = {"distance_evaluations": "distance_evaluations", "distinct_slots": "distinct_scored_slots",
        "expanded_nodes": "expanded_nodes", "edges_examined": "edges_examined", "filter_checks": "filter_checks",
        "attempts": "attempts"}


def read(path):
    return json.loads(path.read_text())


def line(value):
    return (json.dumps(value, separators=(",", ":")) + "\n").encode()


def frozen_requests(preset, dataset, manifest, frozen):
    identity = manifest["identity"]
    seed = identity["spec"]["seed"]
    assert identity["input"] == frozen["datasets"][preset] == digest(dataset / "dataset.json")
    assert identity["split"] == "test" and identity["stage"] == "heldout"
    gold_path = dataset / "gold-test.jsonl"
    assert identity["gold"] == digest(gold_path)
    gold = {row["query_id"]: row["slices"][PRIMARY[preset]] for row in load_jsonl(gold_path)}
    tasks = {}
    for row in load_jsonl(dataset / "workload-test.jsonl"):
        tag, = (item["tag"] for item in row["requests"] if item["slice"] == PRIMARY[preset])
        key = row["query_id"]
        assert key not in tasks and gold[key]["tag"] == tag
        tasks[key] = {"op": "query", "vector": row["vector"], "tag": tag}
    assert tasks.keys() == gold.keys()
    cells = {item["key"]: item["query"] for item in identity["spec"]["cells"] if item["key"] in PLANS}
    assert set(cells) == set(PLANS if seed == SEEDS[0] else PLANS[1:])
    static, adaptive = ({k: v for k, v in cells[plan].items() if k != "plan"} for plan in PLANS[1:])
    assert static == adaptive and static["k"] == 10
    assert static["limit"] == frozen["choice"]["initial_limit"]
    assert static["planner"]["threshold"] == frozen["choice"]["threshold"]
    assert static["planner"]["max_limit"] == frozen["maximum"]
    return tasks, gold, cells


def primary_rows(directory, manifest, tasks, cells, primary):
    path = directory / "timings.csv"
    assert digest(path) == manifest["outputs"]["timings.csv"]
    passes = manifest["identity"]["spec"]["passes"]
    stored = {}
    with path.open(newline="") as stream:
        for row in csv.DictReader(stream):
            if row["slice"] != primary or row["cell"] not in cells:
                continue
            # Dataset digest, index fingerprint, seed and shared policy are fixed inside this run.
            query = row["query_id"]
            key = (tasks[query]["tag"], query, int(row["pass"]), row["cell"])
            assert key not in stored, key
            stored[key] = row
    expected = {(task["tag"], query, rep, cell) for query, task in tasks.items()
                for rep in range(passes) for cell in cells}
    assert stored.keys() == expected, (len(expected - stored.keys()), len(stored.keys() - expected))
    return stored, passes


def replay(cli, schema, tasks, cells, seed, base, rows_end, scratch):
    with tempfile.TemporaryFile(mode="w+b", dir=scratch) as results:
        base.seek(rows_end)
        base.truncate()
        base.write(line({"op": "stats"}))
        for task, spec in itertools.product(tasks.values(), cells.values()):
            base.write(line({**task, **spec}))
        base.seek(0)
        subprocess.run([cli, "batch", "--dim", str(schema["dimensions"]), "--metric", schema["metric"],
                        "--seed", str(seed), "--input", "-"], stdin=base, stdout=results, check=True, timeout=600)
        results.seek(0)
        for sequence in range(1, schema["base_rows"] + 1):
            assert json.loads(results.readline())["sequence"] == sequence
        graph = json.loads(results.readline())
        assert graph["live"] == schema["base_rows"] and graph["dead"] == 0
        assert graph["graph_config"]["seed"] == str(seed)
        assert graph["graph_config"]["m"] == 16 and graph["graph_config"]["ef_construction"] == 128
        observed = {}
        for key, plan in itertools.product(tasks, cells):
            result = json.loads(results.readline())
            assert result["plan_requested"] == plan
            observed[key, plan] = result
        assert not results.readline()
    return graph["graph_fingerprint"], observed


def stage(result):
    if not result["eligible_count"]:
        return "no_eligible"
    if result["reason"] == "small_posting":
        return "small_posting"
    first = result["attempts"][0]
    assert first["plan"] == "graph_post"
    return "first_fill" if first["returned"] == min(result["k"], result["eligible_count"]) else "yield_decision"


def route(result):
    return [(step["plan"], step["limit"], step["ef_search"]) for step in result["attempts"]], result["reason"]


def compare_raw(result, row):
    assert row["ids"] == "|".join(str(hit["id"]) for hit in result["hits"])
    assert (row["plan_used"], row["reason"], row["stop_reason"]) == tuple(result[k] for k in (
        "plan_used", "reason", "stop_reason"))
    assert int(row["eligible"]) == result["eligible_count"] and int(row["returned"]) == result["returned"]
    assert int(row["dead_dropped"]) == (result["dead_dropped"] or 0)
    for raw, key in WORK.items():
        assert int(row[raw]) == (result["counters"][key] or 0), (raw, result, row)


def percentiles(directory, raw, passes, slice_id, cells):
    groups = defaultdict(list)
    for (_, _, rep, plan), row in raw.items():
        groups[plan, rep].append(int(row["ns"]))
    with (directory / "summary.csv").open(newline="") as stream:
        saved = {(row["cell"], int(row["pass"])): row for row in csv.DictReader(stream)
                 if row["slice"] == slice_id and row["stratum"] == "all"}
    result = {}
    for plan in cells:
        values = []
        for rep in range(passes):
            times = sorted(groups[plan, rep])
            n = len(times)
            p50, p95 = (times[(n * p + 99) // 100 - 1] for p in (50, 95))
            reported = saved[plan, rep]
            assert (n, p50, p95) == tuple(int(reported[key]) for key in ("n", "p50_ns", "p95_ns"))
            values.append({"n": n, "p50_ns": p50, "p95_ns": p95})
        result[plan] = {"passes": values, **{key: statistics.median(row[key] for row in values)
                                            for key in ("p50_ns", "p95_ns")}}
    return result


def quality(observed, tasks, gold, plan):
    results = [observed[key, plan] for key in tasks]
    returned = [{hit["id"] for hit in answer["hits"]} for answer in results]
    truth = [set(gold[key]["ids"]) for key in tasks]
    assert all(answer["eligible_count"] == gold[key]["eligible"] for answer, key in zip(results, tasks, strict=True))
    eligible = [answer["eligible_count"] for answer in results]
    return {"eligible_range": [min(eligible), max(eligible)], "queries": len(results),
            "recall": statistics.mean(len(ids & target) / len(target) for ids, target in zip(returned, truth) if target),
            "fill": statistics.mean(len(ids) / len(target) for ids, target in zip(returned, truth) if target),
            "mean_distances": statistics.mean(answer["counters"]["distance_evaluations"] for answer in results),
            "fallbacks": sum(answer["reason"] in ("retry_cap", "low_local_yield") and
                             answer["plan_used"] == "exact_filtered" for answer in results)}


def review_run(cli, folder, entry, dataset, schema, frozen, base, rows_end, out):
    preset, seed = entry["preset"], entry["seed"]
    directory = folder / "runs" / entry["native"]
    manifest = read(directory / "manifest.json")
    assert manifest["run_id"] == entry["native"] and manifest["identity"]["spec"]["seed"] == seed
    tasks, gold, cells = frozen_requests(preset, dataset, manifest, frozen)
    raw, passes = primary_rows(directory, manifest, tasks, cells, PRIMARY[preset])
    timings = percentiles(directory, raw, passes, PRIMARY[preset], cells)
    graph, observed = replay(cli, schema, tasks, cells, seed, base, rows_end, out)
    assert graph == manifest["native"]["graph"]["fingerprint"]
    path = out / f"{preset}-{seed}.jsonl"
    stages = Counter(dict.fromkeys(("no_eligible", "small_posting", "first_fill", "yield_decision"), 0))
    route_changes = work_changes = 0
    with path.open("wb") as stream:
        for query, task in tasks.items():
            static, adaptive = (observed[query, plan] for plan in PLANS[1:])
            branch = stage(adaptive)
            assert branch == stage(static)
            stages[branch] += 1
            route_changed = route(static) != route(adaptive)
            assert not route_changed or branch == "yield_decision"
            route_changes += route_changed
            work_changes += static["attempts"] != adaptive["attempts"]
            for plan in cells:
                for rep in range(passes):
                    compare_raw(observed[query, plan], raw[task["tag"], query, rep, plan])
            stream.write(line({"dataset": manifest["identity"]["input"], "graph": graph, "seed": seed,
                               "slice": PRIMARY[preset], "tag": task["tag"], "query_id": query, "stage": branch,
                               "static": static, "adaptive": adaptive}))
    print(f"{preset} seed {seed}: {dict(stages)}, {route_changes} route changes, {work_changes} work changes", flush=True)
    return {"preset": preset, "seed": seed, "run_id": manifest["run_id"], "graph": graph,
            "recorded_source": manifest["revision"], "recorded_dirty": manifest["dirty"],
            "stages": stages, "route_changes": route_changes, "work_changes": work_changes,
            "matched_rows": len(raw), "plans": {plan: {**timings[plan], **quality(observed, tasks, gold, plan)}
                                                  for plan in cells}}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cli", type=Path, default=Path("build/release/rank241"))
    parser.add_argument("--recorded", type=Path, default=Path("artifacts/phase-07"))
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    frozen = read(args.recorded / "frozen.json")
    entries = read(args.recorded / "heldout-runs.json")
    assert {(row["preset"], row["seed"]) for row in entries} == set(itertools.product(PRIMARY, SEEDS))
    assert len(entries) == len(PRIMARY) * len(SEEDS)
    args.out.mkdir(parents=True, exist_ok=False)
    reviewed = []
    for preset in PRIMARY:
        dataset = ROOT / preset
        schema = checked(dataset)
        tags = load_jsonl(dataset / "tags.jsonl")
        vectors = np.memmap(dataset / "vectors.f32", dtype="<f4", mode="r",
                            shape=(schema["base_rows"], schema["dimensions"]))
        with tempfile.TemporaryFile(mode="w+b", dir=args.out) as base:
            for slot, (row, vector) in enumerate(zip(tags, vectors, strict=True)):
                assert slot == row["id"]
                base.write(line({"op": "upsert", **row, "vector": vector.tolist()}))
            rows_end = base.tell()
            for entry in (row for row in entries if row["preset"] == preset):
                reviewed.append(review_run(args.cli.resolve(), args.recorded, entry, dataset, schema, frozen,
                                           base, rows_end, args.out))
    (args.out / "routing.json").write_text(json.dumps(reviewed, indent=2) + "\n")


if __name__ == "__main__":
    main()

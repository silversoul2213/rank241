"""Verify native observations against the independent corpus and summarize raw rows."""

import csv
import json
import math
from collections import defaultdict
from dataclasses import dataclass, field
from pathlib import Path


def parse_ids(text):
    return [int(value) for value in text.split("|")] if text else []


def percentile(values, q):
    return sorted(values)[math.ceil(len(values) * q) - 1]


@dataclass
class Stats:
    ns: list = field(default_factory=list)
    quality_n: int = 0
    recall: float = 0
    fill: float = 0
    full: int = 0
    false_empty: int = 0
    full_but_wrong: int = 0
    no_match_correct: int = 0
    fallback: int = 0
    distances: int = 0
    distance_n: int = 0
    cutoff_losses: int = 0
    graph_misses: int = 0
    approximate_recoveries: int = 0

    def record(self, row):
        self.ns.append(int(row["ns"]))
        if row["recall"] is not None:
            self.quality_n += 1
            self.recall += row["recall"]
            self.fill += row["fill"]
            self.full += row["fill"] == 1
            self.false_empty += int(row["returned"]) == 0
            self.full_but_wrong += row["fill"] == 1 and row["recall"] < 1
        else:
            self.no_match_correct += int(row["returned"]) == 0
        self.fallback += row["fallback"]
        if row["distance_evaluations"] != "":
            self.distances += int(row["distance_evaluations"])
            self.distance_n += 1
        self.cutoff_losses += row["cutoff_losses"]
        self.graph_misses += row["graph_misses"]
        self.approximate_recoveries += row["approximate_recoveries"]

    def summary(self):
        n = len(self.ns)
        q = self.quality_n
        return {
            "n": n, "quality_n": q, "p50_ns": percentile(self.ns, .50), "p95_ns": percentile(self.ns, .95),
            "p99_ns": percentile(self.ns, .99) if n >= 1000 else None,
            "mean_recall": self.recall / q if q else None, "mean_fill": self.fill / q if q else None,
            "full_rate": self.full / q if q else None, "false_empty_rate": self.false_empty / q if q else None,
            "full_but_wrong": self.full_but_wrong, "no_match_correct": self.no_match_correct,
            "fallback_rate": self.fallback / n,
            "mean_distance_evaluations": self.distances / self.distance_n if self.distance_n else None,
            "cutoff_losses": self.cutoff_losses, "graph_misses": self.graph_misses,
            "approximate_recoveries": self.approximate_recoveries,
        }


def load_jsonl(path):
    with path.open() as stream:
        return [json.loads(line) for line in stream]


def enrich(row, gold, spec, tags, native, proximity_cut):
    target = gold["slices"][row["slice"]]
    truth = target["ids"]
    returned = parse_ids(row["ids"])
    attempted = parse_ids(row["shortlist"])
    tag = target["tag"]
    k = spec["query"].get("k", 10)
    expected = min(k, target["eligible"])
    assert int(row["eligible"]) == target["eligible"] and len(truth) == expected
    assert len(returned) == int(row["returned"]) == len(set(returned)) <= expected, row
    assert all(0 <= i < len(tags) and (tag is None or tag in tags[i]) for i in returned), row
    assert len(attempted) == len(set(attempted)) and all(0 <= i < len(tags) for i in attempted)
    if spec["query"]["plan"] in ("static", "adaptive"):
        assert len(returned) == expected
    overlap = len(set(truth) & set(returned))
    prefix_losses = graph_misses = recoveries = 0
    if native and row["plan_used"] in ("exact_filtered", "exact_post"):
        valid = [i for i in truth] if row["plan_used"] == "exact_filtered" else [
            i for i, rank in zip(truth, target["global_ranks"], strict=True) if rank <= spec["query"]["limit"]
        ]
        assert returned == valid, (row, valid, target)
        truth_scores = dict(zip(truth, target["distances"], strict=True))
        measured = [float(part) for part in row["distances"].split("|")] if row["distances"] else []
        assert len(measured) == len(valid)
        assert all(math.isclose(distance, truth_scores[i], rel_tol=2e-14, abs_tol=4e-15)
                   for i, distance in zip(valid, measured, strict=True)), (row, truth_scores)
    if native and spec["query"]["plan"] == "graph_post":
        limit = spec["query"]["limit"]
        already = set(returned)
        candidates = set(attempted)
        for i, rank in zip(truth, target["global_ranks"], strict=True):
            if i in already:
                recoveries += rank > limit
            elif rank > limit:
                prefix_losses += 1
            else:
                assert i not in candidates, row
                graph_misses += 1
    radius = gold["centroid0_distance"]
    return {**row, "truth_ids": "|".join(map(str, truth)), "exact_depth": target["depth"],
            "recall": overlap / expected if expected else None, "fill": len(returned) / expected if expected else None,
            "fallback": int(row["reason"] in ("low_local_yield", "retry_cap") and row["plan_used"] == "exact_filtered"),
            "cutoff_losses": prefix_losses, "graph_misses": graph_misses, "approximate_recoveries": recoveries,
            "density40": target["local_hits40"], "proximity": "" if radius is None else
            ("closer_centroid0" if radius <= proximity_cut else "farther_centroid0")}


def summarize(directory, dataset, gold_path, spec, native=True):
    inputs = load_jsonl(gold_path)
    gold = {row["query_id"]: row for row in inputs}
    assert len(gold) == len(inputs)
    radii = sorted(row["centroid0_distance"] for row in inputs if row["centroid0_distance"] is not None)
    proximity_cut = radii[len(radii) // 2] if radii else 0
    tags = [set(row["tags"]) for row in load_jsonl(dataset / "tags.jsonl")]
    cells = {row["key"]: row for row in spec["cells"]}
    groups = defaultdict(Stats)
    visited = set()
    with (directory / "timings.csv").open(newline="") as raw, (directory / "queries.csv").open("w", newline="") as output:
        writer = None
        for observation in csv.DictReader(raw):
            i = observation["query_id"]
            slice_id = observation["slice"]
            cell = observation["cell"]
            pass_id = int(observation["pass"])
            key = (i, slice_id, cell, pass_id)
            assert key not in visited and 0 <= pass_id < spec["passes"] and int(observation["ns"]) > 0, observation
            visited.add(key)
            row = enrich(observation, gold[i], cells[cell], tags, native, proximity_cut)
            if writer is None:
                writer = csv.DictWriter(output, fieldnames=list(row))
                writer.writeheader()
            writer.writerow(row)
            group = (cell, slice_id, pass_id)
            groups[(*group, "all")].record(row)
            if row["proximity"]:
                groups[(*group, row["proximity"])].record(row)
            if slice_id != "unfiltered":
                density = row["density40"]
                groups[(*group, "density_" + ("0" if density == 0 else "1to3" if density <= 3 else "4plus"))].record(row)
    expected = set()
    for query_id, item in gold.items():
        for slice_id, reference in item["slices"].items():
            for cell, definition in cells.items():
                scope = definition.get("scope", "all")
                if definition.get("slices") and slice_id not in definition["slices"]:
                    continue
                tag = reference["tag"]
                if scope == "all" or (scope == "filtered" and tag) or (scope == "unfiltered" and tag is None):
                    expected.update((query_id, slice_id, cell, i) for i in range(spec["passes"]))
    assert visited == expected, (len(visited), len(expected))
    summaries = [{"cell": cell, "slice": slice_id, "pass": pass_id, "stratum": stratum, **group.summary()}
                 for (cell, slice_id, pass_id, stratum), group in sorted(groups.items())]
    with (directory / "summary.csv").open("w", newline="") as output:
        writer = csv.DictWriter(output, fieldnames=list(summaries[0]))
        writer.writeheader()
        writer.writerows(summaries)
    return summaries

"""Schedule serial native measurements and freeze the policy from validation only."""

import csv
import hashlib
import json
import platform
import statistics
import subprocess
import sys
from pathlib import Path

from bench_data import ROOT, checked, generate
from bench_metrics import summarize
from bench_oracle import exact
from synthetic import digest

OUT = Path("artifacts/phase-07")
RUNS = OUT / "runs"
FREEZE = OUT / "frozen.json"
SEEDS = (241, 613, 997)
BREADTHS = (10, 20, 40, 80, 160, 320)
LIMITS = (10, 40, 160, 640)
THRESHOLDS = (64, 256, 1024)
PRIMARY = {"scale": "cluster_1", "tickets": "broad"}
BUILD = Path("build/bench")


def system(*args):
    try:
        return subprocess.check_output(args, text=True, stderr=subprocess.DEVNULL).strip()
    except (OSError, subprocess.CalledProcessError):
        return ""


def host():
    return {"os": platform.platform(), "cpu": system("sysctl", "-n", "machdep.cpu.brand_string") or platform.processor(),
            "ram_bytes": int(system("sysctl", "-n", "hw.memsize") or
                             int(next(line.split()[1] for line in Path("/proc/meminfo").read_text().splitlines()
                                      if line.startswith("MemTotal:"))) * 1024),
            "python": platform.python_version()}


def power():
    status = system("pmset", "-g", "batt")
    return status.splitlines()[0] if status else "unrecorded"


def capture(path, value):
    path.write_text(json.dumps(value, sort_keys=True, indent=2) + "\n", encoding="utf-8")


def cell(key, plan, scope="all", slices=None, **settings):
    return {"key": key, "scope": scope, "slices": slices or [],
            "query": {"plan": plan, "k": 10, **settings}}


def comparator_cells():
    return [cell(f"graph-ef{breadth}", "graph_post", "unfiltered", limit=10, ef_search=breadth)
            for breadth in BREADTHS]


def policy(key, plan, threshold, limit, scope="all", slices=None):
    return cell(key, plan, scope, slices, limit=limit,
                planner={"threshold": threshold, "max_limit": 1280, "max_attempts": 6})


def measure(preset, split, stage, cells, *, seed=241, backend="rank241", reason="initial"):
    dataset = ROOT / preset
    inputs = checked(dataset)
    truth = exact(dataset, split)
    binary = BUILD / ("rank241_bench" if backend == "rank241" else "rank241_hnswlib")
    machine = host()
    release = system("git", "rev-parse", "HEAD")
    dirty = bool(system("git", "status", "--porcelain"))
    spec = {"v": 1, "seed": seed, "warmups": 100, "passes": 3, "cells": cells}
    identity = {"preset": preset, "split": split, "stage": stage, "backend": backend, "machine": machine,
                "input": digest(dataset / "dataset.json"), "gold": digest(truth), "binary": digest(binary),
                "spec": spec, "run_reason": reason}
    run_id = hashlib.sha256(json.dumps(identity, sort_keys=True).encode()).hexdigest()[:20]
    directory = RUNS / run_id
    manifest_path = directory / "manifest.json"
    if manifest_path.exists():
        cached = json.loads(manifest_path.read_text())
        assert cached["identity"] == identity
        for file, fingerprint in cached["outputs"].items():
            assert digest(directory / file) == fingerprint, file
        print(f"Using verified {stage} {preset} {backend} seed {seed} run {run_id}", flush=True)
        return directory
    if directory.exists():
        raise RuntimeError(f"Partial run at {directory}. Preserve it and use a correction reason.")
    directory.mkdir(parents=True)
    capture(directory / "spec.json", spec)
    before = power()
    command = [str(binary), "run", "--data", str(dataset), "--split", split,
               "--spec", str(directory / "spec.json"), "--out", str(directory)]
    print(f"Running {stage} {preset} {backend} seed {seed}, {len(cells)} cells, run {run_id}", flush=True)
    subprocess.run(command, check=True)
    after = power()
    summaries = summarize(directory, dataset, truth, spec, backend == "rank241")
    native_stats = json.loads((directory / "native.json").read_text())
    assert int(native_stats["timed_calls"]) == sum(int(row["n"]) for row in summaries if row["stratum"] == "all")
    assert native_stats["threads"] == 1 and native_stats["mode"] == "memory"
    command_db = json.loads((BUILD / "compile_commands.json").read_text())
    flags = sorted({flag for item in command_db for flag in item["command"].split()
                    if flag.startswith(("-O", "-std=", "-DNDEBUG", "-ffp-contract", "-fno-fast-math"))})
    manifest = {
        "run_id": run_id, "identity": identity, "revision": release, "dirty": dirty, "data": inputs,
        "native": native_stats, "compile_flags": flags, "power_before": before, "power_after": after,
        "power_changed": before != after, "thermal_conditions": "ambient temperature unrecorded",
        "storage": {"mode": "memory", "wal_bytes": None, "snapshot_bytes": None, "checkpoint_ms": None},
        "commands": command, "outputs": {name: digest(directory / name) for name in
                                         ("timings.csv", "queries.csv", "summary.csv", "native.json", "spec.json")},
    }
    capture(manifest_path, manifest)
    return directory


def smoke(reason):
    generate("smoke")
    specs = [
        cell("exact_filtered", "exact_filtered"),
        cell("exact_post", "exact_post", "filtered", limit=40),
        cell("graph_post", "graph_post", "filtered", limit=40, ef_search=80),
        *[policy(plan, plan, 256, 40) for plan in ("expand", "static", "adaptive")],
        *comparator_cells(),
    ]
    paths = [measure("smoke", "test", "smoke", specs, reason=reason),
             measure("smoke", "test", "smoke", comparator_cells(), backend="hnswlib", reason=reason)]
    capture(OUT / "smoke-runs.json", [path.name for path in paths])
    return paths


def summaries(directory, key, slice_id):
    with (directory / "summary.csv").open(newline="") as stream:
        return [row for row in csv.DictReader(stream)
                if row["cell"] == key and row["slice"] == slice_id and row["stratum"] == "all"]


def performance(rows):
    assert len(rows) == 3
    return {"mean_recall": statistics.mean(float(row["mean_recall"]) for row in rows),
            "fill": min(float(row["mean_fill"]) for row in rows),
            "p95_ns": statistics.median(int(row["p95_ns"]) for row in rows),
            "p95_pass_ns": [int(row["p95_ns"]) for row in rows], "n": [int(row["n"]) for row in rows]}


def tune(reason):
    if FREEZE.exists() and reason == "initial":
        frozen = json.loads(FREEZE.read_text())
        assert all(digest(ROOT / preset / "dataset.json") == value for preset, value in frozen["datasets"].items())
        print("Using the frozen validation selection.", flush=True)
        return frozen
    smoke(reason)
    by_preset = {}
    for preset, primary in PRIMARY.items():
        specs = [cell("exact_filtered", "exact_filtered"), *comparator_cells()]
        specs += [cell(f"graph-l{limit}", "graph_post", "filtered", limit=limit, ef_search=2 * limit) for limit in LIMITS]
        specs += [cell(f"post-l{limit}", "exact_post", "filtered", [primary], limit=limit) for limit in LIMITS]
        specs += [policy(f"{plan}-t{threshold}-l{limit}", plan, threshold, limit, "filtered", [primary])
                  for limit in LIMITS for threshold in THRESHOLDS for plan in ("static", "adaptive")]
        by_preset[preset] = measure(preset, "validation", "validation", specs, reason=reason)
    options = []
    for threshold in THRESHOLDS:
        for limit in LIMITS:
            observed = {}
            costs = []
            for preset, primary in PRIMARY.items():
                directory = by_preset[preset]
                exact_work = performance(summaries(directory, "exact_filtered", primary))
                for plan in ("static", "adaptive"):
                    quality = performance(summaries(directory, f"{plan}-t{threshold}-l{limit}", primary))
                    observed[f"{preset}/{plan}"] = quality
                    costs.append(quality["p95_ns"] / exact_work["p95_ns"])
            qualified = all(result["mean_recall"] >= .95 and result["fill"] == 1.0 for result in observed.values())
            options.append({"threshold": threshold, "initial_limit": limit, "qualified": qualified,
                            "worst_relative_p95": max(costs), "observed": observed})
    qualifiers = [option for option in options if option["qualified"]]
    choice = min(qualifiers, key=lambda option: (option["worst_relative_p95"], option["threshold"], option["initial_limit"])) \
        if qualifiers else next(row for row in options if row["threshold"] == 256 and row["initial_limit"] == 40)
    frozen = {"v": 1, "qualified": bool(qualifiers), "choice": choice, "maximum": 1280,
              "selection_rule": "Require recall >= 0.95 and fill 1 for both plans on both primary validation slices. "
              "Minimize the worst median-pass p95 ratio to exact_filtered. Break ties by threshold then initial limit. "
              "If none qualify, carry the default configuration as a diagnostic finalist.",
              "reason": reason, "validation_runs": {preset: directory.name for preset, directory in by_preset.items()},
              "datasets": {preset: digest(ROOT / preset / "dataset.json") for preset in PRIMARY}, "options": options}
    if FREEZE.exists():
        previous = FREEZE.with_name("frozen-" + digest(FREEZE)[:16] + ".json")
        previous.write_bytes(FREEZE.read_bytes())
    capture(FREEZE, frozen)
    print(f"Frozen threshold {choice['threshold']}, L {choice['initial_limit']}, qualified={bool(qualifiers)}", flush=True)
    return frozen


def final(reason):
    frozen = json.loads(FREEZE.read_text())
    if any(digest(ROOT / preset / "dataset.json") != fingerprint for preset, fingerprint in frozen["datasets"].items()):
        raise RuntimeError("Dataset changed after the validation freeze")
    threshold = frozen["choice"]["threshold"]
    limit = frozen["choice"]["initial_limit"]
    records = []
    for preset in PRIMARY:
        exact(ROOT / preset, "test")
        for seed in SEEDS:
            specs = [*comparator_cells(),
                     cell("graph_post", "graph_post", "filtered", limit=limit, ef_search=2 * limit),
                     *[policy(plan, plan, threshold, limit) for plan in ("expand", "static", "adaptive")]]
            if seed == SEEDS[0]:
                specs += [cell("exact_filtered", "exact_filtered"), cell("exact_post", "exact_post", "filtered", limit=limit)]
            native = measure(preset, "test", "heldout", specs, seed=seed, reason=reason)
            competitor = measure(preset, "test", "heldout", comparator_cells(), seed=seed,
                                 backend="hnswlib", reason=reason)
            records.append({"preset": preset, "seed": seed, "native": native.name,
                            "hnswlib": competitor.name, "shared_exact_seed": SEEDS[0]})
            capture(OUT / "heldout-progress.json", records)
    capture(OUT / "heldout-runs.json", records)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    command = sys.argv[1]
    reason = " ".join(sys.argv[2:]).strip() or "initial"
    {"smoke": smoke, "tune": tune, "final": final}[command](reason)


if __name__ == "__main__":
    main()

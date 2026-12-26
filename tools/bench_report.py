"""Regenerate the auditable report from stored single-query observations."""

import csv
import hashlib
import json
import statistics
import sys
import tempfile
from collections import Counter, defaultdict
from pathlib import Path

from bench_charts import charts
from bench_data import ROOT, checked
from bench_metrics import load_jsonl, summarize
from bench_runs import FREEZE, OUT, PRIMARY, RUNS, SEEDS, capture, performance, summaries
from bench_sources import HNSW_DIGEST
from bench_ticket import observations, ticket_replay
from synthetic import digest


def check_run(directory, regenerate):
    manifest = json.loads((directory / "manifest.json").read_text())
    identity = manifest["identity"]
    assert directory.name == manifest["run_id"]
    dataset = ROOT / identity["preset"]
    assert checked(dataset) == manifest["data"]
    assert digest(dataset / "dataset.json") == identity["input"]
    gold = dataset / f"gold-{identity['split']}.jsonl"
    assert digest(gold) == identity["gold"]
    for item, fingerprint in manifest["outputs"].items():
        assert digest(directory / item) == fingerprint, (directory, item)
    if regenerate:
        with tempfile.TemporaryDirectory(prefix="rank241-audit-", dir=OUT) as scratch:
            output = Path(scratch)
            (output / "timings.csv").symlink_to((directory / "timings.csv").resolve())
            evidence = summarize(output, dataset, gold, identity["spec"], identity["backend"] == "rank241")
            assert sum(row["n"] for row in evidence if row["stratum"] == "all") == manifest["native"]["timed_calls"]
            assert digest(output / "summary.csv") == manifest["outputs"]["summary.csv"]
            assert digest(output / "queries.csv") == manifest["outputs"]["queries.csv"]
    if identity["preset"] == "scale" and identity["split"] == "test":
        assert 0 < manifest["native"]["peak_rss_bytes"] < 2 * 2**30
    return manifest


def record_tables(report, entries):
    for filename in ("queries.csv", "summary.csv"):
        with (report / filename).open("w", newline="") as stream:
            writer = None
            for entry in entries:
                for backend in ("native", "hnswlib"):
                    source = RUNS / entry[backend] / filename
                    with source.open(newline="") as raw:
                        for row in csv.DictReader(raw):
                            record = {"run_id": entry[backend], "preset": entry["preset"], "seed": entry["seed"],
                                      "backend": "rank241" if backend == "native" else backend, **row}
                            if writer is None:
                                writer = csv.DictWriter(stream, fieldnames=record.keys())
                                writer.writeheader()
                            writer.writerow(record)


def primary_table(entries):
    records = []
    for entry in entries:
        preset, primary = entry["preset"], PRIMARY[entry["preset"]]
        exact_run = next(x["native"] for x in entries if x["preset"] == preset and x["seed"] == SEEDS[0])
        exact = performance(summaries(RUNS / exact_run, "exact_filtered", primary))
        static = performance(summaries(RUNS / entry["native"], "static", primary))
        adaptive = performance(summaries(RUNS / entry["native"], "adaptive", primary))
        savings = 1 - adaptive["p95_ns"] / static["p95_ns"]
        bar = min(static["mean_recall"], adaptive["mean_recall"]) >= .95 and static["fill"] == adaptive["fill"] == 1
        qualifies = bar and adaptive["mean_recall"] + .005 >= static["mean_recall"] and savings >= .10
        records.append({**entry, "slice": primary, "exact_run": exact_run, "exact": exact,
                        "static": static, "adaptive": adaptive, "relative_p95_reduction": savings,
                        "quality_bar": bar, "promising": qualifies})
    return records


def verify_freeze(frozen, entries):
    for option in frozen["options"]:
        costs = []
        for preset, slice_id in PRIMARY.items():
            directory = RUNS / frozen["validation_runs"][preset]
            exact = performance(summaries(directory, "exact_filtered", slice_id))
            for plan in ("static", "adaptive"):
                key = f"{plan}-t{option['threshold']}-l{option['initial_limit']}"
                observed = performance(summaries(directory, key, slice_id))
                assert observed == option["observed"][f"{preset}/{plan}"]
                costs.append(observed["p95_ns"] / exact["p95_ns"])
        assert max(costs) == option["worst_relative_p95"]
        assert option["qualified"] == all(point["fill"] == 1 and point["mean_recall"] >= .95
                                           for point in option["observed"].values())
    qualified = [item for item in frozen["options"] if item["qualified"]]
    assert frozen["qualified"] == bool(qualified)
    if qualified:
        assert frozen["choice"] == min(qualified, key=lambda row: (
            row["worst_relative_p95"], row["threshold"], row["initial_limit"]))
    for entry in entries:
        native = json.loads((RUNS / entry["native"] / "manifest.json").read_text())["identity"]
        assert native["split"] == "test" and native["stage"] == "heldout"
        assert native["input"] == frozen["datasets"][entry["preset"]] and native["spec"]["seed"] == entry["seed"]
        for cell in native["spec"]["cells"]:
            query = cell["query"]
            if query["plan"] in ("static", "adaptive", "expand"):
                assert query["limit"] == frozen["choice"]["initial_limit"]
                assert query["planner"]["threshold"] == frozen["choice"]["threshold"]
                assert query["planner"]["max_limit"] == frozen["maximum"]


def verify_splits():
    for preset in PRIMARY:
        directory = ROOT / preset
        manifest = checked(directory)
        validation = load_jsonl(directory / "workload-validation.jsonl")
        test = load_jsonl(directory / "workload-test.jsonl")
        for split, rows in (("validation", validation), ("test", test)):
            assert len({row["query_id"] for row in rows}) == len(rows) == manifest["splits"][split]
        assert not {row["query_id"] for row in validation}.intersection(row["query_id"] for row in test)
        if preset == "tickets":
            for rows, count in ((validation, 10), (test, 30)):
                histogram = Counter(row["intent"] for row in rows)
                assert len(histogram) == 77 and set(histogram.values()) == {count}
        else:
            assert len(set(manifest["streams"].values())) == len(manifest["streams"])


def matched_recall(entries):
    result = []
    for entry in entries:
        if entry["seed"] != SEEDS[0]:
            continue
        points = {
            backend: [performance(summaries(RUNS / entry[backend], f"graph-ef{ef}", "unfiltered"))
                      for ef in (10, 20, 40, 80, 160, 320)]
            for backend in ("native", "hnswlib")
        }
        for lower, upper in ((.995, 1.001), (.99, .995), (.975, .99), (.95, .975)):
            in_band = {backend: [point for point in curve if lower <= point["mean_recall"] < upper]
                       for backend, curve in points.items()}
            if all(in_band.values()):
                result.append({"preset": entry["preset"], "band": [lower, min(upper, 1.0)],
                               **{backend: min(curve, key=lambda point: point["p95_ns"])
                                  for backend, curve in in_band.items()}})
                break
    return result


def counterexample(entries):
    hardest = None
    routing = []
    for entry in entries:
        timings = defaultdict(lambda: defaultdict(list))
        work = {}
        for row in observations(RUNS / entry["native"]):
            if row["slice"] == PRIMARY[entry["preset"]] and row["cell"] in ("adaptive", "static"):
                timings[row["query_id"]][row["cell"]].append(int(row["ns"]))
                signature = {key: row[key] for key in (
                    "ids", "distance_evaluations", "distinct_slots", "expanded_nodes", "edges_examined",
                    "filter_checks", "attempts", "plan_used", "reason", "recall", "fill", "eligible")}
                previous = work.setdefault((row["query_id"], row["cell"]), signature)
                assert previous == signature, (entry, row["query_id"], row["cell"])
        changed = sum(work[(query, "static")] != work[(query, "adaptive")] for query in timings)
        routing.append({"run_id": entry["native"], "preset": entry["preset"], "seed": entry["seed"],
                        "queries": len(timings), "changed": changed,
                        "min_eligible": min(int(value["eligible"]) for value in work.values())})
        for query, plans in sorted(timings.items()):
            diff = statistics.median(plans["adaptive"]) - statistics.median(plans["static"])
            if diff > 0 and (hardest is None or diff > hardest["delta_ns"]):
                hardest = {**entry, "query_id": query, "delta_ns": diff,
                           "static_pass_ns": plans["static"], "adaptive_pass_ns": plans["adaptive"],
                           "static_work": work[(query, "static")], "adaptive_work": work[(query, "adaptive")]}
    return hardest, routing


def write_report(report, frozen, table, ticket, losing, routing, controls, verified):
    hosts = {item["identity"]["machine"]["cpu"] for item in verified}
    platforms = {item["identity"]["machine"]["os"] for item in verified}
    compilers = {item["native"]["compiler"] for item in verified}
    peak = max(item["native"]["peak_rss_bytes"] for item in verified if item["identity"]["preset"] == "scale"
               and item["identity"]["split"] == "test" and item["identity"]["backend"] == "rank241")
    observations = sum(item["native"]["timed_calls"] for item in verified)
    lines = ["# Rank 241 evaluation", "",
        "The held-out search runs use one CPU thread and preloaded vectors. The hnswlib adapter uses its "
        "float score implementation and normalizes cosine inputs. The unfiltered curves show the measured "
        "recall range of each engine. [Measurement protocol](../../../../docs/method.md)", "",
        f"The measurements ran on {', '.join(sorted(hosts))}, {', '.join(sorted(platforms))}, "
        f"with {', '.join(sorted(compilers))}. "
        f"The verification covers {observations:,} serialized observations including smoke and validation. "
        f"The highest native scale test resident memory was {peak / 2**20:.1f} MiB. "
        "[Run manifest](manifest.json) · [Persistent storage measurements](../../../../docs/evidence/05.md)", "",
        "## Shared validation choice", "",
        f"Threshold {frozen['choice']['threshold']}, initial L {frozen['choice']['initial_limit']}, cap {frozen['maximum']}. "
        f"Validation qualification was **{'met' if frozen['qualified'] else 'unmet'}**. "
        "[Recorded selection](../../frozen.json)", "",
        "| Preset and slice | Seed | Queries per pass | Static recall | Adaptive recall | Exact p95 ms | "
        "Static p95 ms | Adaptive p95 ms | Adaptive p95 reduction |",
        "|---|---:|---:|---:|---:|---:|---:|---:|---:|"]
    for row in table:
        s, a, e = row["static"], row["adaptive"], row["exact"]
        lines.append(f"| {row['preset']} {row['slice']} | {row['seed']} | {s['n'][0]} | {s['mean_recall']:.4f} | "
                     f"{a['mean_recall']:.4f} | {e['p95_ns'] / 1e6:.3f} | {s['p95_ns'] / 1e6:.3f} | "
                     f"{a['p95_ns'] / 1e6:.3f} | {row['relative_p95_reduction']:.1%} |")
    lines += ["", "The p95 columns use the median of three passes. The exact measurements from seed "
              "241 are shared across graph seeds. [Pass-level measurements](summary.csv)", "",
              "## Hypothesis", ""]
    for preset, slice_id in PRIMARY.items():
        rows = [row for row in table if row["preset"] == preset]
        result = "met the promising criterion" if all(row["promising"] for row in rows) else "failed the promising criterion"
        faster = sum(row["exact"]["p95_ns"] < min(row["static"]["p95_ns"], row["adaptive"]["p95_ns"]) for row in rows)
        lines.append(f"- **{preset} {slice_id}** {result}. Exact postings had lower median-pass p95 than both policies "
                     f"at {faster} of {len(rows)} graph seeds. [Native runs](../../heldout-runs.json)")
    noisy = [(row["preset"], row["seed"], plan) for row in table for plan in ("static", "adaptive")
             if max(row[plan]["p95_pass_ns"]) > 1.2 * min(row[plan]["p95_pass_ns"])]
    lines += ["", f"The primary policy table has {len(noisy)} plan-and-seed cells whose maximum pass p95 "
              f"exceeds the minimum by more than 20%. All observations remain included."]
    changed = sum(row["changed"] for row in routing)
    pairs = sum(row["queries"] for row in routing)
    worst_estimate = 10 * (frozen["choice"]["initial_limit"] + 2)
    lines += ["", f"Plans differed in outcome or recorded work for {changed:,} of {pairs:,} query-and-seed pairs "
              f"on the two primary slices. [Run manifest](manifest.json)"]
    lines += ["", "[Launch routing audit of the recorded reference runs]"
              "(../../../../docs/evidence/07.md#launch-routing-audit)"]
    if not changed and min(row["min_eligible"] for row in routing) > worst_estimate and frozen["maximum"] >= worst_estimate:
        lines += ["", f"With starting L={frozen['choice']['initial_limit']} and k=10, a nonempty first shortlist "
                  f"caps the smoothed estimate at {worst_estimate}, below the smallest primary posting and the retry cap. "
                  "For these slices the estimate could leave both policies on the same retry path. "
                  "A follow-up could preregister a slice where the first shortlist has a chance to cross the fallback boundary. "
                  "[Planner implementation](../../../../src/planner.cpp)"]
    lines += ["", "## Unfiltered native controls", "",
              "For seed 241, choose the most accurate recall band containing points from both engines, "
              "then use the smallest measured median-pass p95 per engine within that band. "
              "M and construction breadth are 16 and 128 for both. [Unfiltered curves](quality-latency.svg)", ""]
    for item in controls:
        n, h = item["native"], item["hnswlib"]
        lines.append(f"- **{item['preset']}**, n={n['n'][0]} per pass. Rank 241 recorded "
                     f"{n['mean_recall']:.4f} recall and {n['p95_ns'] / 1e6:.3f} ms. hnswlib recorded "
                     f"{h['mean_recall']:.4f} recall and {h['p95_ns'] / 1e6:.3f} ms.")
    for preset in sorted(set(PRIMARY) - {row["preset"] for row in controls}):
        lines.append(f"- **{preset}** had no pair in the same recall band. Its native curves appear separately.")
    lines += ["", "## Cases", "",
              f"The representative ticket is {ticket['query_id']}. The fixed graph plan underfilled "
              f"{ticket['underfilled']} of {ticket['n']} broad-filter queries at seed 241. The replay uses "
              f"anonymized row IDs and the intent supplied by the experiment. [Ticket replay](ticket-replay.json)"]
    if losing:
        adaptive = losing["adaptive_work"]
        static = losing["static_work"]
        lines += ["", f"The largest observed paired adaptive slowdown on a primary slice was {losing['query_id']} "
                  f"at seed {losing['seed']}, with median adaptive minus static time of {losing['delta_ns'] / 1e6:.3f} ms. "
                  f"Adaptive used {adaptive['distance_evaluations']} distance evaluations in {adaptive['attempts']} "
                  f"attempts ({adaptive['reason']}). Static used {static['distance_evaluations']} evaluations in "
                  f"{static['attempts']} attempts ({static['reason']}). "
                  f"[Raw query rows](../../runs/{losing['native']}/queries.csv)", ""]
        if adaptive == static:
            lines += ["Those counters and outcomes agree, so repeat paired timings to tell scheduling variation "
                      "from instrumentation or control overhead."]
        else:
            lines += ["A change in the work selected after the first shortlist can change the elapsed time. "
                      "Trace both policies on the same request, then repeat paired timings with identical initial yield."]
    lines += ["", "## Reproduce", "", "- [Recorded queries](queries.csv)", "- [Percentiles and denominators](summary.csv)",
              "- [Quality and latency](quality-latency.svg)", "- [Exact depth](depth-cdf.svg)",
              "- [Per-ID loss breakdown](miss-breakdown.svg)", "- [Run manifest](manifest.json)",
              "", "After make bench-final, run make report. Timings can reflect scheduler and thermal variation. "
              "The labels provide the predicate. The oracle measures agreement with exact nearest vectors within it."]
    (report / "report.md").write_text("\n".join(lines) + "\n", encoding="utf-8")


def main():
    frozen = json.loads(FREEZE.read_text())
    entries = json.loads((OUT / "heldout-runs.json").read_text())
    assert len(entries) == len(PRIMARY) * len(SEEDS)
    assert {(row["preset"], row["seed"]) for row in entries} == {(preset, seed) for preset in PRIMARY for seed in SEEDS}
    smoke = json.loads((OUT / "smoke-runs.json").read_text())
    ids = smoke + list(frozen["validation_runs"].values()) + [row[key] for row in entries for key in ("native", "hnswlib")]
    verified = [check_run(RUNS / run_id, "--verify" in sys.argv) for run_id in ids]
    verify_splits()
    verify_freeze(frozen, entries)
    report_id = hashlib.sha256((digest(FREEZE) + "".join(ids)).encode()).hexdigest()[:20]
    report = OUT / "report" / report_id
    report.mkdir(parents=True, exist_ok=True)
    table = primary_table(entries)
    controls = matched_recall(entries)
    losing, routing = counterexample(entries)
    record_tables(report, entries)
    ticket = ticket_replay(entries, report, frozen)
    charts(report, entries, table)
    write_report(report, frozen, table, ticket, losing, routing, controls, verified)
    outputs = ("queries.csv", "summary.csv", "quality-latency.svg", "depth-cdf.svg", "miss-breakdown.svg",
               "report.md", "ticket-replay.json")
    capture(report / "manifest.json", {
        "id": report_id, "heldout_runs": entries, "validation_runs": frozen["validation_runs"], "smoke_runs": smoke,
        "primary": table, "counterexample": losing, "primary_routing": routing,
        "ticket_case": ticket["case_id"], "unfiltered_controls": controls,
        "history": [{"run": item["run_id"], "observations": item["native"]["timed_calls"]} for item in verified],
        "locks": {name: digest(Path(name)) for name in ("tools/core.lock", "bench/sources.json",
                  "bench/macos-arm64.lock", "bench/linux-x86_64.lock", "third_party/dependencies.sha256")},
        "hnswlib_archive_sha256": HNSW_DIGEST, "outputs": {name: digest(report / name) for name in outputs},
    })
    capture(OUT / "latest-report.json", {"path": str(report), "manifest": digest(report / "manifest.json")})
    print(f"Verified evidence from {len(verified)} native runs. Report at {report / 'report.md'}.", flush=True)


if __name__ == "__main__":
    main()

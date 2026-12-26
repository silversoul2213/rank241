import json
import subprocess
import sys
from pathlib import Path

from debug_fixtures import OUT, cli_run, export, grid_graph_query, pack, write
from fixtures import write_lines


def checked(cli, directory, fixture="grid", code=0, *options):
    return cli_run(cli, "check", "--fixture", fixture, "--case", OUT / directory, *options, code=code)


def test_audit(cli, reference):
    manifest = OUT / "external-manifest.json"
    write(manifest, {key: reference[key] for key in ("dataset_fingerprint", "metric", "sequence")})
    query = {"query_id": "grid-b-40", "vector": reference["query"]["vector"], "tag": "B",
             "k": 10, "limit": 40, "returned_ids": []}
    requests = OUT / "external.jsonl"
    write_lines(requests, [query, {**query, "query_id": "with-history", "candidate_ids": reference["prefix_ids"]}])
    destination = OUT / "audit"
    summary = cli_run(cli, "audit", "--fixture", "grid", "--input", requests, "--out", destination,
                      "--manifest", manifest)
    assert summary["verified"] == 2 and summary["worst"]["recall"] == 0
    without, with_history = map(json.loads, (destination / "audit.jsonl").read_text().splitlines())
    assert without["actual_external_cause"] == with_history["actual_external_cause"] == "unknown"
    assert all(row["observed_outcome"] == "outcome_only" for row in without["targets"])
    assert all(row["observed_outcome"] == "exact_prefix_loss" for row in with_history["targets"])
    assert all(row["exact_prefix_would_lose"] for row in with_history["targets"])
    mismatched = OUT / "wrong-manifest.json"
    write(mismatched, {"dataset_fingerprint": reference["dataset_fingerprint"], "metric": "cosine",
                       "sequence": reference["sequence"]})
    mismatch = cli_run(cli, "audit", "--fixture", "grid", "--input", requests, "--out", OUT / "mismatch",
                       "--manifest", mismatched)
    assert mismatch["snapshot_mismatches"] == mismatch["unverified"] == 2
    assert not mismatch["verified"] and mismatch["worst"] is None
    unverified = json.loads((OUT / "mismatch" / "audit.jsonl").read_text().splitlines()[0])
    assert unverified["exact_depth"] is None and unverified["replay_command"]
    duplicate = OUT / "duplicate-queries.jsonl"
    write_lines(duplicate, [query, query])
    error = cli_run(cli, "audit", "--fixture", "grid", "--input", duplicate, "--out", OUT / "duplicate",
                    "--manifest", manifest, code=2)
    assert error["code"] == "invalid_query_id" and error["line"] == 2 and error["committed_prefix"] == 1
    overflow = OUT / "overfilled.jsonl"
    write_lines(overflow, [{**query, "k": 1, "returned_ids": [4958, 5058]}])
    error = cli_run(cli, "audit", "--fixture", "grid", "--input", overflow, "--out", OUT / "overflow",
                    "--manifest", manifest, code=2)
    assert error["code"] == "invalid_ids" and error["line"] == 1 and error["committed_prefix"] == 0


def test_graph_quality(cli):
    query = {"vector": [0, 0], "tag": "tie", "k": 1, "limit": 3, "ef_search": 3, "plan": "graph_post"}
    export(cli, "tiny-quality", "tiny", query, "--assert", "quality")
    checked_quality = checked(cli, "tiny-quality", "tiny", 0, "--seed", "997")
    assert checked_quality["graph_changed"] and checked_quality["recall"] == checked_quality["fill"] == 1


def test_target_stages(cli):
    # All four outcomes for the same eligible ID come from changing native breadth at fixed L.
    for breadth, state, events in (
        (10, "never_scored", set()),
        (160, "scored_not_admitted", {"score", "reject"}),
        (240, "evicted", {"score", "admit", "evict"}),
        (250, "outside_final_limit", {"score", "admit"}),
    ):
        name = f"grid-breadth-{breadth}"
        query = {**grid_graph_query(), "limit": 10, "ef_search": breadth}
        manifest = export(cli, name, "grid", query)
        target = next(target for target in manifest["targets"] if target["id"] == 4958)
        assert target["trace_state"] == state and not target["in_prefix"] and not target["returned"]
        assert not manifest["trace"]["truncated"]
        recorded = (json.loads(line) for line in (OUT / name / "events.jsonl").read_text().splitlines())
        decisions = {row["event"] for row in recorded if row.get("id") == 4958 and row["layer"] == 0
                     and row["event"] in {"score", "admit", "reject", "evict"}}
        assert decisions == events, (breadth, decisions)


def main():
    cli = sys.argv[1]
    grid, miss = pack(cli)
    assert len(grid["exact_ids"]) == 10 and grid["observed_ids"] == []
    assert all(target["cause"] == "exact_prefix_loss" for target in grid["targets"])
    assert grid["result"]["plan_used"] == "graph_post" and grid["result"]["counters"]["attempts"] == 1
    assert any(target["cause"] == "graph_shortlist_miss" for target in miss["targets"])
    assert miss["fill"] == 1 and miss["recall"] < 1
    assert checked(cli, "graph-grid")["ok"] and checked(cli, "graph-miss", "smoke")["ok"]
    assert checked(cli, "graph-grid", "grid", 4, "--seed", "997")["code"] == "stale_graph"

    exact = json.loads(Path("fixtures/query-b.json").read_text())
    broken = export(cli, "broken-replay", "grid", exact)
    export(cli, "broken-quality", "grid", exact, "--assert", "quality")
    assert checked(cli, "broken-replay")["recall"] == 0
    assert checked(cli, "broken-quality", "grid", 4)["code"] == "quality_shortfall"
    repaired = export(cli, "repaired", "grid", {**exact, "plan": "exact_filtered"}, "--assert", "quality")
    assert checked(cli, "repaired")["recall"] == checked(cli, "repaired")["fill"] == 1
    assert repaired["observed_ids"] == broken["exact_ids"]

    truncated = export(cli, "truncated", "grid", grid_graph_query(), "--trace-events", "2")
    assert truncated["trace"]["truncated"] and truncated["trace"]["events"] == 2
    assert truncated["observed_ids"] == grid["observed_ids"] and truncated["result"]["counters"] == grid["result"]["counters"]
    assert all(target["trace_state"] == "unknown" and target["scored_upper"] is None
               for target in truncated["targets"])
    assert checked(cli, "truncated")["ok"]
    rows = Path("fixtures/grid.jsonl").read_text().splitlines()
    changed = OUT / "changed-grid.jsonl"
    first = json.loads(rows[0])
    first["vector"][0] = 0.25
    rows[0] = json.dumps(first)
    changed.write_text("\n".join(rows) + "\n", encoding="utf-8")
    failure = cli_run(cli, "check", "--dim", "2", "--rows", changed, "--case", OUT / "broken-replay", code=4)
    assert failure["code"] == "stale_dataset"
    invalid_dir = OUT / "invalid-schema"
    invalid_dir.mkdir(exist_ok=True)
    write(invalid_dir / "case.json", {**grid, "v": 2})
    assert checked(cli, "invalid-schema", "grid", 4)["code"] == "invalid_schema"

    for case in (grid, miss, broken, repaired):
        result = subprocess.run(["sh", "-c", case["reproduce"]], capture_output=True, text=True, check=True)
        assert [hit["id"] for hit in json.loads(result.stdout)["hits"]] == case["observed_ids"]
    test_audit(cli, broken)
    test_graph_quality(cli)
    test_target_stages(cli)
    print("Native graph and exact cases replayed. Bad quality exited 4, and the repaired case passed.")
    print("Trace truncation, stale corpus, schema, reproduction commands and external history checks passed.")


if __name__ == "__main__":
    main()

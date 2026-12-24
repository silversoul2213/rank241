import json
import random
import subprocess
import sys
from pathlib import Path

from debug_fixtures import cli_run, write
from fixtures import write_lines

OUT = Path("artifacts/phase-06")
PUBLIC = Path("web/public/replays")
PLANS = ("expand", "static", "adaptive")


def row(i, tags):
    return {"op": "upsert", "id": i, "vector": [i], "tags": tags}


def corpus():
    for i in range(900):
        tags = []
        if i in (14, 99):
            tags.append("few")
        if i < 300:
            tags.append("ready")
        if i == 0 or 50 <= i < 349:
            tags.append("retry")
        if i >= 600:
            tags.append("far")
        yield row(i, tags)


def request(tag, plan, *, k=10, cap=1280, threshold=256, calls=6, limit=None, vector=(0.25,)):
    req = {"op": "query", "tag": tag, "plan": plan, "vector": vector, "k": k}
    if plan in PLANS:
        req["planner"] = {"threshold": threshold, "max_limit": cap, "max_attempts": calls}
    if limit is not None:
        req["limit"] = limit
    return req


def ops(cli, operations):
    proc = subprocess.run([cli, "batch", "--dim", "1", "--input", "-"], text=True, capture_output=True,
                          input="".join(json.dumps(op) + "\n" for op in operations), timeout=20)
    assert proc.returncode == 0, proc.stderr
    return [json.loads(line) for line in proc.stdout.splitlines()]


def validate(req, actual, rows):
    eligible = {item["id"] for item in rows if req["tag"] in item["tags"]}
    target = min(len(eligible), req["k"])
    ids = [hit["id"] for hit in actual["hits"]]
    assert actual["eligible_count"] == len(eligible)
    assert len(ids) == len(set(ids)) == actual["returned"] <= target
    assert set(ids) <= eligible
    if req["plan"] != "expand":
        assert len(ids) == target, (req, actual)
    attempt = actual["attempts"]
    work = actual["counters"]
    assert work["attempts"] == len(attempt)
    assert all(point["counters"]["attempts"] == 1 for point in attempt)
    for key in ("distance_evaluations", "filter_checks", "expanded_nodes", "edges_examined"):
        assert (work[key] or 0) == sum(point["counters"][key] or 0 for point in attempt), (key, actual)
    assert max((a["counters"]["distinct_scored_slots"] for a in attempt), default=0) <= work["distinct_scored_slots"]
    assert work["distinct_scored_slots"] <= work["distance_evaluations"]
    graph_attempts = [point for point in attempt if point["plan"] == "graph_post"]
    cap = min(len(rows), req.get("planner", {}).get("max_limit", 1280))
    assert len(graph_attempts) <= req.get("planner", {}).get("max_attempts", 6)
    assert all(a["limit"] <= cap and a["ef_search"] == 2 * a["limit"] for a in graph_attempts)
    for a, b in zip(graph_attempts, graph_attempts[1:]):
        assert b["limit"] == min(cap, 2 * a["limit"]) > a["limit"], "first attempt was counted again"


def tombstones(cli):
    base = [row(i, ["A"]) for i in range(50)]
    create_graph = {"op": "query", "tag": "A", "plan": "graph_post", "vector": [0],
                    "k": 10, "limit": 10, "ef_search": 20}
    repeated = base[:10] * 2
    requirements = [request("A", plan, cap=10, threshold=0, limit=10) for plan in PLANS]
    responses = ops(cli, base + [create_graph] + repeated + requirements)[-len(PLANS):]
    for req, response in zip(requirements, responses, strict=True):
        validate(req, response, base)
        assert response["attempts"][0]["dead_dropped"] > 0
        assert response["attempts"][0]["returned"] < 10
    assert responses[0]["returned"] < 10
    return responses


def main():
    cli = sys.argv[1]
    OUT.mkdir(parents=True, exist_ok=True)
    PUBLIC.mkdir(parents=True, exist_ok=True)
    rows = list(corpus())
    data = OUT / "rows.jsonl"
    write_lines(data, rows)
    cases = {
        "none": request("none", "adaptive"),
        "few": request("few", "static"),
        "immediate": request("ready", "adaptive"),
        "retry": request("retry", "adaptive"),
        "misleading_static": request("retry", "static", cap=120),
        "misleading_adaptive": request("retry", "adaptive", cap=120),
        "expand": request("far", "expand", cap=80),
        "static": request("far", "static", cap=80),
        "adaptive": request("far", "adaptive", cap=80),
        "exact_filtered": request("far", "exact_filtered"),
    }
    rng = random.Random(241)
    randomized = [
        request(rng.choice(["none", "few", "ready", "retry", "far"]), plan,
                k=rng.randrange(1, 11), cap=rng.choice([20, 80, 300, 1280]),
                threshold=rng.choice([0, 256, 400]), calls=rng.randrange(1, 7),
                vector=(rng.random() * 900,))
        for _ in range(100) for plan in ("static", "adaptive")
    ]
    queries = list(cases.values()) + randomized
    observed = ops(cli, rows + queries)[-len(queries):]
    for req, actual in zip(queries, observed, strict=True):
        validate(req, actual, rows)
    actual = dict(zip(cases, observed[:len(cases)], strict=True))
    assert actual["none"]["reason"] == "no_eligible" and not actual["none"]["attempts"]
    assert actual["few"]["reason"] == "small_posting" and actual["few"]["returned"] == 2
    assert actual["immediate"]["reason"] == "graph_filled" and len(actual["immediate"]["attempts"]) == 1
    assert actual["retry"]["plan_used"] == "graph_post"
    assert [a["limit"] for a in actual["retry"]["attempts"]] == [40, 80]
    assert actual["misleading_static"]["reason"] == "graph_filled"
    assert actual["misleading_adaptive"]["reason"] == "low_local_yield"
    assert actual["adaptive"]["reason"] == "low_local_yield"
    assert actual["static"]["reason"] == "retry_cap" and actual["static"]["plan_used"] == "exact_filtered"
    assert actual["expand"]["reason"] == "retry_cap" and actual["expand"]["returned"] < 10
    assert len(actual["static"]["attempts"]) == 3 and len(actual["adaptive"]["attempts"]) == 2
    assert actual["static"]["attempts"][0] == actual["adaptive"]["attempts"][0]
    dead_cases = tombstones(cli)

    manifest_request = OUT / "static-fallback.json"
    write(manifest_request, cases["static"])
    destination = OUT / "static-fallback"
    cli_run(cli, "explain", "--dim", "1", "--input", data, "--request", manifest_request, "--out", destination)
    manifest = json.loads((destination / "case.json").read_text())
    events = [json.loads(line) for line in (destination / "events.jsonl").read_text().splitlines()]
    assert not manifest["trace"]["truncated"]
    slot_union = {event["slot"] for event in events if event["event"] == "score"} | set(range(600, 900))
    assert len(slot_union) == manifest["result"]["counters"]["distinct_scored_slots"]
    assert [a["plan"] for a in manifest["attempt_evidence"]] == ["graph_post", "graph_post", "exact_filtered"]
    assert [(event["attempt"], event["reason"]) for event in events if event["event"] == "switch"] == [(3, "retry_cap")]
    assert cli_run(cli, "check", "--dim", "1", "--rows", data, "--case", destination)["ok"]

    exact = {hit["id"] for hit in actual["exact_filtered"]["hits"]}
    assert exact == set(range(600, 610))
    write(OUT / "policy-results.json", {"cases": actual, "tombstone_cases": dead_cases,
                                        "randomized_queries": len(randomized)})
    replay = {"v": 1, "records": len(rows), "eligible": actual["static"]["eligible_count"],
              "config": cases["static"]["planner"], "k": 10, "results": {}}
    for plan in ("exact_filtered", *PLANS):
        result = actual[plan]
        replay["results"][plan] = {**result, "recall": len(exact & {hit["id"] for hit in result["hits"]}) / len(exact)}
    write(PUBLIC / "planner.json", replay)
    print(f"Planner exactness of fill, bounds and counters verified on {len(queries)} queries and tombstone cases.")
    for plan in replay["results"]:
        entry = replay["results"][plan]
        print(f"{plan}: {entry['reason']}, {entry['returned']} returned, "
              f"{entry['counters']['distance_evaluations']} distances across {entry['counters']['attempts']} attempts")


if __name__ == "__main__":
    main()

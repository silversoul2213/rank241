"""Cumulative exact gate. Fixtures and truth are evaluated outside the native engine."""

import csv
import json
import math
import random
import struct
import subprocess
import sys
from pathlib import Path

from check_pilot import EXPECTED
from reference_grid import audit, ids, masks, x, y

OUT = Path("artifacts/phase-01")
GRID = "fixtures/grid.jsonl"


def write_json(path, value):
    path.write_text(json.dumps(value, separators=(",", ":")) + "\n", encoding="utf-8")


def invoke(cli, *args, input_text=None):
    process = subprocess.run([cli, *args], input=input_text, capture_output=True, text=True)
    assert process.returncode == 0, (args, process.returncode, process.stderr)
    return process.stdout


def check_grid(cli, *, pilot=True):
    descriptions = {}
    grid_order = (((8 * (x - 49) - 2)**2 + (8 * (y - 49) - 3)**2) * 10_000 + ids).argsort()
    exact_order = grid_order.tolist()
    gold = {"ranking": exact_order, "filters": {}}
    for tag, mask in zip(("A", "B", "S"), masks.values(), strict=True):
        target_ids, target_ranks = audit(4949, mask)
        explanation = json.loads(invoke(
            cli, "explain", "--dim", "2", "--input", GRID,
            "--request", f"fixtures/query-{tag.lower()}.json", "--out", str(OUT / tag)
        ))
        assert explanation["global_order"] == exact_order
        assert explanation["live_count"] == 10_000
        assert explanation["observed"]["eligible_count"] == 100
        assert explanation["observed"]["counters"]["distance_evaluations"] == 10_000
        assert explanation["observed"]["shortlist_size"] == 40
        assert explanation["filtered"]["counters"]["distance_evaluations"] == 100
        assert [hit["id"] for hit in explanation["targets"]] == target_ids.tolist()
        assert [hit["global_rank"] for hit in explanation["targets"]] == target_ranks.tolist()
        assert set(explanation["eligible_ids"]) == set(ids[mask].tolist())
        assert [hit["id"] for hit in explanation["observed"]["hits"]] == target_ids[target_ranks <= 40].tolist()
        descriptions[tag] = {
            "eligible_ids": explanation["eligible_ids"], "targets": explanation["targets"],
            "posting_scan": explanation["filtered"]["counters"],
        }
        gold["filters"][tag] = {"ids": target_ids.tolist(), "global_ranks": target_ranks.tolist()}
    write_json(OUT / "grid-gold.json", gold)

    valid_cutoffs = (40, 240, 241, 250, 299, 300)
    requests = [
        {"op": "query", "vector": [49.25, 49.375], "tag": "B", "k": 10,
         "plan": "exact_post", "limit": limit} for limit in valid_cutoffs
    ]
    encoded = Path(GRID).read_text() + "".join(json.dumps(item) + "\n" for item in requests)
    responses = invoke(cli, "batch", "--dim", "2", "--input", "-", input_text=encoded).splitlines()
    cutoffs = [json.loads(response) for response in responses[-len(requests):]]
    assert [answer["returned"] for answer in cutoffs] == [0, 0, 1, 4, 9, 10]
    for limit, answer in zip(valid_cutoffs, cutoffs, strict=True):
        assert [hit["id"] for hit in answer["hits"]] == [
            hit["id"] for hit in descriptions["B"]["targets"] if hit["global_rank"] <= limit
        ]
        assert answer["counters"]["distance_evaluations"] == 10_000
        assert answer["counters"]["filter_checks"] == limit
    native = json.loads((OUT / "B/explanation.json").read_text())
    write_json(OUT / "grid-replay.json", {
        "v": 1, "fixture": "grid", "width": 100, "height": 100, "metric": native["metric"],
        "query": native["query"]["vector"], "k": native["query"]["k"],
        "ranking": native["global_order"], "filters": descriptions,
        "initial_limit": native["query"]["limit"],
        "global_scan": native["observed"]["counters"],
        "posting_work": native["posting_work"],
    })
    write_json(OUT / "cutoff-responses.json", dict(zip(valid_cutoffs, cutoffs, strict=True)))
    print(native["summary"])

    if not pilot:
        return
    invoke(cli, "grid-pilot", "--input", GRID, "--out", str(OUT / "grid-sweep.csv"))
    expected = EXPECTED.splitlines()
    with (OUT / "grid-sweep.csv").open(newline="", encoding="utf-8") as stream:
        rows = list(csv.DictReader(stream))
    assert len(rows) == 6
    for i, row in enumerate(rows):
        group, offset = divmod(i, 3)
        expect_limit, empty, full, recall = expected[4 * group + offset + 1].split()
        median = expected[4 * group].split()[-1]
        assert row["tag"] == ("B", "S")[group]
        assert (row["limit"], row["empty"], row["full"], row["median_depth"]) == (expect_limit, empty, full, median)
        assert (row["queries"], row["denominator"]) == ("10000", "100000")
        assert int(row["hits"]) == round(float(recall) * int(row["denominator"]))
    print("Native 10,000-query sweep matches all six independent grid cells.")


def float32(x):
    return struct.unpack("=f", struct.pack("=f", x))[0]


def norm(vector):
    total = 0.0
    for value in vector:
        total += value * value
    return math.sqrt(total)


def score(query, vector, metric, query_norm):
    total = 0.0
    if metric == "l2sq":
        for a, b in zip(query, vector, strict=True):
            delta = a - b
            total += delta * delta
        return total
    for a, b in zip(query, vector, strict=True):
        total += a * b
    return 1.0 - max(-1.0, min(1.0, total / (query_norm * norm(vector))))


def compare_tiny(cli):
    rng = random.Random(241)
    queries = 0
    for dimensions in (1, 2, 7, 32):
        for metric in ("l2sq", "cosine"):
            state = {}
            operations = []
            expected = []
            sequence = 0

            def push(op, outcome):
                operations.append(op)
                expected.append(outcome)

            def random_vector():
                values = [float32(rng.choice([-2, -.1, 0, 0, .1, 2])) for _ in range(dimensions)]
                if metric == "cosine" and not any(values):
                    values[-1] = 1.0
                return values

            def replace(record_id, tags=None):
                nonlocal sequence
                vector = random_vector()
                if tags is None:
                    tags = rng.choices(["common", "rare", "é", "tie", "Common"], k=rng.randrange(5))
                state[record_id] = vector, list(dict.fromkeys(tags))
                sequence += 1
                push({"op": "upsert", "id": record_id, "vector": vector, "tags": tags},
                     {"op": "upsert", "changed": True, "sequence": sequence})

            for record_id in range(200):
                replace(record_id, ["common", "common"] if record_id < 100 else [])
            for iteration in range(125):
                record_id = rng.randrange(300)
                if iteration % 3:
                    replace(record_id)
                else:
                    changed = record_id in state
                    state.pop(record_id, None)
                    sequence += changed
                    push({"op": "erase", "id": record_id}, {"op": "erase", "changed": changed, "sequence": sequence})
                found = {"op": "get", "id": record_id, "found": record_id in state, "sequence": sequence}
                if record_id in state:
                    found["vector"], found["tags"] = state[record_id]
                push({"op": "get", "id": record_id}, found)

                vector = random_vector()
                tag = rng.choice([None, "common", "none", "rare", "Common", "é", "tie"])
                k = rng.choice([1, 3, 10, 100])
                limit = rng.choice([k, max(40, k), 65_536])
                plan = rng.choice(["exact_post", "exact_filtered"])
                request = {"op": "query", "vector": vector, "k": k, "plan": plan, "limit": limit}
                if tag is not None:
                    request["tag"] = tag
                eligible = {i for i, (_, tags) in state.items() if tag is None or tag in tags}
                population = state.keys() if plan == "exact_post" else eligible
                qnorm = norm(vector)
                ranked = sorted((score(vector, state[i][0], metric, qnorm), i) for i in population)
                depth = limit if plan == "exact_post" else len(ranked)
                hits = [{"id": i, "distance": distance} for distance, i in ranked[:depth] if i in eligible][:k]
                push(request, {
                    "eligible_count": len(eligible), "hits": hits, "sequence": sequence,
                    "distance_evaluations": len(population) if eligible else 0,
                })
                queries += 1
            request = "".join(json.dumps(op) + "\n" for op in operations)
            raw = invoke(cli, "batch", "--dim", str(dimensions), "--metric", metric,
                         "--input", "-", input_text=request)
            for op, output, gold in zip(operations, raw.splitlines(), expected, strict=True):
                actual = json.loads(output)
                if op["op"] == "query":
                    for key in ("eligible_count", "hits", "sequence"):
                        assert actual[key] == gold[key], (metric, dimensions, op, key, actual[key], gold[key])
                    assert actual["returned"] == len(gold["hits"])
                    assert actual["counters"]["distance_evaluations"] == gold["distance_evaluations"]
                    if actual["eligible_count"] == 0:
                        assert actual["reason"] == actual["stop_reason"] == "no_eligible"
                else:
                    assert actual == gold, (metric, dimensions, op, actual, gold)
    assert queries == 1000
    print(f"{queries:,} seeded queries passed, with interleaved replacements, erases and gets.")


def check_invalid(cli):
    valid = '{"op":"upsert","id":7,"vector":[1,2],"tags":["keep"]}\n'
    def encoded(operation):
        return json.dumps(operation) + "\n"

    def query(**kwargs):
        return encoded({"op": "query", "vector": [1, 2], **kwargs})

    def upsert(**kwargs):
        return encoded({"op": "upsert", "id": 7, "vector": [1, 2], **kwargs})

    cases = [
        (upsert(vector=[1]), "dimension_mismatch"),
        (upsert(vector=[1e10 + 1, 2]), "invalid_vector"),
        (upsert(vector=["x", 2]), "invalid_vector"),
        (upsert(tags=[""]), "invalid_tag"),
        (upsert(tags=["é" * 33]), "invalid_tag"),
        (upsert(tags=[str(i) for i in range(33)]), "too_many_tags"),
        (upsert(**{"id": -1}), "invalid_id"),
        (upsert(**{"id": 1.0}), "invalid_id"),
        (upsert(**{"id": 1 << 53}), "invalid_id"),
        (query(k=0), "invalid_k"),
        (query(k=101), "invalid_k"),
        (query(k=10, plan="exact_post", limit=9), "invalid_limit"),
        (query(k=10, plan="exact_post", limit=65537), "invalid_limit"),
        (query(plan="missing"), "invalid_plan"),
        ('{"op":"query","vector":[NaN,2]}\n', "invalid_json"),
        ('{"op":"get","id":1,"id":2}\n', "duplicate_field"),
        ('{"op":"query","vector":[0,1]}\0\n', "invalid_json"),
        ("{}\n", "missing_field"),
        ("\n", "invalid_json"),
        (" " * (256 * 1024 + 1) + "\n", "line_too_long"),
    ]
    for entry, code in cases:
        result = subprocess.run([cli, "batch", "--dim", "2", "--input", "-"],
                                input=valid + entry + valid, capture_output=True, text=True)
        assert result.returncode == 2, (code, result)
        assert len(result.stdout.splitlines()) == 1
        error = json.loads(result.stderr)
        assert error["line"] == 2 and error["committed_prefix"] == 1 and error["code"] == code, (code, error)
    for operation in (query(vector=[0, 0]), upsert(vector=[0, 0])):
        result = subprocess.run([cli, "batch", "--dim", "2", "--metric", "cosine", "--input", "-"],
                                input=valid + operation, capture_output=True, text=True)
        assert result.returncode == 2 and json.loads(result.stderr)["code"] == "zero_norm"
    op = upsert(**{"id": (1 << 53) - 1, "tags": ["é" * 32] * 33})
    output = invoke(cli, "batch", "--dim", "2", "--input", "-",
                    input_text=op + query(k=100, tag="é" * 32).rstrip("\n"))
    assert json.loads(output.splitlines()[-1])["hits"] == [{"id": (1 << 53) - 1, "distance": 0}]
    print(f"{len(cases) + 2} invalid input and committed-prefix checks passed.")


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    cli = sys.argv[1]
    if "--replay-only" in sys.argv[2:]:
        check_grid(cli, pilot=False)
        return
    check_invalid(cli)
    compare_tiny(cli)
    check_grid(cli)


if __name__ == "__main__":
    main()

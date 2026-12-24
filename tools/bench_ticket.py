import csv
import json
import subprocess
from pathlib import Path

import numpy as np

from bench_data import ROOT, checked
from bench_metrics import load_jsonl, parse_ids
from bench_runs import RUNS, SEEDS, capture
from fixtures import write_lines


def observations(directory):
    with (directory / "queries.csv").open(newline="") as stream:
        yield from csv.DictReader(stream)


def ticket_replay(entries, report, frozen):
    entry = next(x for x in entries if x["preset"] == "tickets" and x["seed"] == SEEDS[0])
    relevant = sorted((row for row in observations(RUNS / entry["native"]) if row["pass"] == "0" and
                       row["cell"] == "graph_post" and row["slice"] == "broad"), key=lambda row: row["query_id"])
    underfilled = [row for row in relevant if float(row["fill"]) < 1.0]
    representative = underfilled[0] if underfilled else relevant[0]
    data = ROOT / "tickets"
    dataset = checked(data)
    request = next(item for item in load_jsonl(data / "workload-test.jsonl")
                   if item["query_id"] == representative["query_id"])
    tag = next(item["tag"] for item in request["requests"] if item["slice"] == "broad")
    limit = frozen["choice"]["initial_limit"]
    local_query = {"op": "query", "vector": request["vector"], "tag": tag, "k": 10,
                   "plan": "graph_post", "limit": limit, "ef_search": 2 * limit}
    tag_rows = load_jsonl(data / "tags.jsonl")
    frame = np.memmap(data / "vectors.f32", mode="r", dtype="<f4",
                      shape=(dataset["base_rows"], dataset["dimensions"]))
    source = data / "replay-base.jsonl"
    if not source.exists():
        write_lines(source, ({"op": "upsert", **tags, "vector": vector.tolist()}
                             for tags, vector in zip(tag_rows, frame, strict=True)))
    artifact = report / "ticket-case"
    request_path = report / "ticket-request.json"
    capture(request_path, local_query)
    common = ["--dim", "384", "--metric", "cosine", "--seed", "241"]
    if (artifact / "case.json").exists():
        command = ["build/bench/rank241", "check", *common, "--rows", str(source), "--case", str(artifact)]
    else:
        command = ["build/bench/rank241", "explain", *common, "--input", str(source),
                   "--request", str(request_path), "--out", str(artifact)]
    subprocess.run(command, stdout=subprocess.DEVNULL, check=True)
    case = json.loads((artifact / "case.json").read_text())
    assert case["observed_ids"] == parse_ids(representative["ids"])
    assert case["exact_ids"] == parse_ids(representative["truth_ids"])
    assert case["graph_fingerprint"] == json.loads((RUNS / entry["native"] / "native.json").read_text())["graph"]["fingerprint"]
    replay = {"v": 1, "dataset": "BANKING77", "run_id": entry["native"], "query_id": request["query_id"],
              "intent": request["intent"], "tag": tag,
              "underfilled": len(underfilled), "n": len(relevant), "limit": limit,
              "eligible": case["result"]["eligible_count"], "k": local_query["k"],
              "ids": case["observed_ids"], "exact_ids": case["exact_ids"], "targets": case["targets"],
              "recall": case["recall"], "fill": case["fill"], "case_id": case["case_id"],
              "dataset_revision": dataset["sources"]["dataset"]["revision"],
              "model_revision": dataset["sources"]["model"]["revision"]}
    capture(report / "ticket-replay.json", replay)
    public = Path("web/public/replays")
    public.mkdir(parents=True, exist_ok=True)
    capture(public / "tickets.json", replay)
    return replay

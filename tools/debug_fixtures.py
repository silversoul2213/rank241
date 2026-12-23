import json
import shutil
import subprocess
import sys
from pathlib import Path

from check_graph import run as run_graph_smoke
from synthetic import smoke

OUT = Path("artifacts/phase-04")
PUBLIC = Path("web/public/replays")


def write(path, payload):
    path.write_text(json.dumps(payload, separators=(",", ":")) + "\n", encoding="utf-8")


def cli_run(cli, *args, code=0):
    result = subprocess.run([cli, *map(str, args)], text=True, capture_output=True)
    assert result.returncode == code, (args, result.returncode, result.stderr)
    return json.loads(result.stdout if code == 0 else result.stderr)


def export(cli, case, fixture, query, *options):
    OUT.mkdir(parents=True, exist_ok=True)
    request = OUT / (case + "-request.json")
    write(request, query)
    destination = OUT / case
    cli_run(cli, "explain", "--fixture", fixture, "--request", request, "--out", destination, *options)
    return json.loads((destination / "case.json").read_text())


def grid_graph_query():
    request = json.loads(Path("fixtures/query-b.json").read_text())
    request.update(plan="graph_post", ef_search=80)
    return request


def pack(cli):
    OUT.mkdir(parents=True, exist_ok=True)
    PUBLIC.mkdir(parents=True, exist_ok=True)
    grid = export(cli, "graph-grid", "grid", grid_graph_query())
    stats_path = Path("artifacts/phase-03/observed-cases.json")
    if stats_path.exists():
        observed = json.loads(stats_path.read_text())["first_miss"]
    else:
        if not Path("data/smoke/manifest.json").exists():
            smoke()
        _, rows = run_graph_smoke(cli, OUT / "preview-smoke")
        observed = next((row for row in rows if row["overlap"] < 10), None)
    if observed is None:
        raise RuntimeError("The held-out smoke run has no observed miss to replay")
    source = next(
        query for query in map(json.loads, Path("data/smoke/test.jsonl").read_text().splitlines())
        if query["query_id"] == observed["query_id"]
    )
    query = {"vector": source["vector"], "k": 10, "plan": "graph_post",
             "limit": observed["limit"], "ef_search": observed["ef_search"]}
    miss = export(cli, "graph-miss", "smoke", query)
    assert set(miss["exact_ids"]) - set(miss["observed_ids"])
    for name in ("graph-grid", "graph-miss"):
        shutil.copyfile(OUT / name / "replay.json", PUBLIC / (name + ".json"))
    return grid, miss


if __name__ == "__main__":
    pack(sys.argv[1])

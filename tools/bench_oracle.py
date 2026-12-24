"""Exhaustive scalar-order NumPy reference. It never invokes the native planner."""

import json
import sys
from pathlib import Path

import numpy as np

from bench_data import ROOT, checked
from synthetic import digest

PREFIX = 1280


def exact(directory, split):
    dataset = checked(directory)
    request_path = directory / f"workload-{split}.jsonl"
    target = directory / f"gold-{split}.jsonl"
    stamp = directory / f"gold-{split}.json"
    signature = {
        "dataset": digest(directory / "dataset.json"),
        "queries": digest(request_path), "oracle": "f64-column-order-v1", "prefix": PREFIX,
    }
    if stamp.exists():
        recorded = json.loads(stamp.read_text())
        if recorded != {**signature, "sha256": digest(target)}:
            raise RuntimeError(f"Oracle cache differs from its recorded inputs: {target}")
        return target
    n, d = dataset["base_rows"], dataset["dimensions"]
    base = np.memmap(directory / "vectors.f32", mode="r", dtype="<f4", shape=(n, d))
    columns = np.ascontiguousarray(base.T, dtype=np.float64)
    tags = {}
    with (directory / "tags.jsonl").open() as stream:
        for i, line in enumerate(stream):
            row = json.loads(line)
            assert row["id"] == i
            for tag in row["tags"]:
                if tag not in tags:
                    tags[tag] = np.zeros(n, dtype=bool)
                tags[tag][i] = True
    eligible = {tag: int(mask.sum()) for tag, mask in tags.items()}
    unconditional = np.ones(n, dtype=bool)
    absent = np.zeros(n, dtype=bool)
    ids = np.arange(n, dtype=np.int64)
    slots = np.empty(n, dtype=np.int64)
    distance = np.empty(n)
    scratch = np.empty(n)
    cosine = dataset["metric"] == "cosine"
    norms = np.zeros(n)
    if cosine:
        for column in columns:
            np.square(column, out=scratch)
            np.add(norms, scratch, out=norms)
        np.sqrt(norms, out=norms)
        assert np.all(norms > 0)
    temporary = target.with_suffix(".tmp")
    count = 0
    with request_path.open() as source, temporary.open("w", encoding="utf-8") as output:
        for line in source:
            row = json.loads(line)
            query = np.asarray(row["vector"], dtype=np.float32).astype(np.float64)
            assert len(query) == d
            distance.fill(0)
            query_norm_sq = 0.0
            for column, value in zip(columns, query, strict=True):
                if cosine:
                    np.multiply(column, value, out=scratch)
                    query_norm_sq += value * value
                else:
                    np.subtract(column, value, out=scratch)
                    np.square(scratch, out=scratch)
                np.add(distance, scratch, out=distance)
            if cosine:
                np.multiply(norms, np.sqrt(query_norm_sq), out=scratch)
                np.divide(distance, scratch, out=distance)
                np.clip(distance, -1.0, 1.0, out=distance)
                np.subtract(1.0, distance, out=distance)
            order = np.lexsort((ids, distance))
            slots[order] = ids + 1
            prefix = order[:PREFIX]
            slices = {}
            for request in row["requests"]:
                tag = request.get("tag")
                mask = unconditional if tag is None else tags.get(tag, absent)
                found = order[mask[order]][:10]
                slices[request["slice"]] = {
                    "tag": tag, "eligible": n if tag is None else eligible.get(tag, 0),
                    "ids": found.tolist(), "distances": distance[found].tolist(),
                    "global_ranks": slots[found].tolist(),
                    "depth": int(slots[found[-1]]) if len(found) else None,
                    "local_hits40": int(mask[prefix[:40]].sum()),
                }
            output.write(json.dumps({"query_id": row["query_id"], "prefix": prefix.tolist(), "slices": slices,
                                     "centroid0_distance": row.get("centroid0_distance")}, separators=(",", ":")) + "\n")
            count += 1
            if count % 100 == 0:
                print(f"{dataset['preset']} {split} oracle {count}/{dataset['splits'][split]}", flush=True)
    assert count == dataset["splits"][split]
    temporary.replace(target)
    stamp.write_text(json.dumps({**signature, "sha256": digest(target)}, indent=2) + "\n", encoding="utf-8")
    return target


if __name__ == "__main__":
    print(exact(ROOT / sys.argv[1], sys.argv[2]))

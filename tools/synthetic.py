"""Generate separate, deterministic base and query streams for the smoke workload."""

import hashlib
import json
from pathlib import Path

import numpy as np

from fixtures import write_lines


def stream(seed):
    return np.random.Generator(np.random.PCG64(seed))


def sample(centroids, count, seed):
    rng = stream(seed)
    labels = np.concatenate([rng.permutation(len(centroids)) for _ in range((count + 49) // 50)])[:count]
    return (centroids[labels] + rng.normal(0, 0.5, (count, centroids.shape[1]))).astype(np.float32), labels


def construct(base_count, dim):
    centroids = stream(241).standard_normal((50, dim))
    base, base_labels = sample(centroids, base_count, 242)
    rng = stream(245)
    ids = np.arange(base_count)
    distances = np.square(base.astype(np.float64) - centroids[0]).sum(axis=1)
    clustered = np.lexsort((ids, distances))
    tags = [[] for _ in ids]
    masks = {}
    for key, fraction in (("001", .001), ("01", .01), ("1", .1), ("5", .5)):
        count = round(base_count * fraction)
        for tag, ordered in ((f"uniform_{key}", rng.permutation(ids)), (f"cluster_{key}", clustered)):
            mask = ordered[:count]
            masks[tag] = count
            for record in mask:
                tags[record].append(tag)
    return centroids, base, base_labels, tags, masks


def digest(path):
    with path.open("rb") as stream_file:
        return hashlib.file_digest(stream_file, "sha256").hexdigest()


def smoke(directory=Path("data/smoke")):
    directory.mkdir(parents=True, exist_ok=True)
    centroids, base, _, tags, masks = construct(5000, 32)
    query, labels = sample(centroids, 100, 244)
    np.save(directory / "base.npy", base, allow_pickle=False)
    np.save(directory / "test.npy", query, allow_pickle=False)
    write_lines(directory / "base.jsonl", (
        {"op": "upsert", "id": i, "vector": vector.tolist(), "tags": tags[i]}
        for i, vector in enumerate(base)
    ))
    write_lines(directory / "test.jsonl", (
        {"op": "query", "query_id": f"smoke-test-{i:04}", "vector": vector.tolist(), "k": 10,
         "cluster": int(labels[i])} for i, vector in enumerate(query)
    ))
    files = ["base.npy", "test.npy", "base.jsonl", "test.jsonl"]
    manifest = {
        "v": 1, "preset": "smoke", "numpy": np.__version__, "dimensions": 32, "metric": "l2sq",
        "streams": {"centroids": 241, "base": 242, "test": 244, "mask_permutations": 245},
        "base_rows": 5000, "test_rows": 100, "validation_rows": 0, "mask_cardinalities": masks,
        "sha256": {file: digest(directory / file) for file in files},
    }
    (directory / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print(f"Smoke base and held-out queries written to {directory}.")


if __name__ == "__main__":
    smoke()

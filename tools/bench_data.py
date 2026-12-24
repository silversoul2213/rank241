"""Write immutable benchmark inputs and separate validation and test query streams."""

import json
import shutil
import sys
from pathlib import Path

import numpy as np

from fixtures import write_lines
from synthetic import construct, digest, sample, smoke

ROOT = Path("data")
SPLITS = ("validation", "test")


def checked(directory):
    manifest = json.loads((directory / "dataset.json").read_text())
    for name, fingerprint in manifest["sha256"].items():
        if digest(directory / name) != fingerprint:
            raise RuntimeError(f"Input changed at {directory / name}")
    return manifest


def write_dataset(name, base, tags, splits, metric, **metadata):
    directory = ROOT / name
    directory.mkdir(parents=True, exist_ok=True)
    assert len(tags) == len(base) and base.dtype == np.float32
    base.astype("<f4", copy=False).tofile(directory / "vectors.f32")
    write_lines(directory / "tags.jsonl", ({"id": i, "tags": values} for i, values in enumerate(tags)))
    inputs = ["vectors.f32", "tags.jsonl"]
    split_sizes = {}
    for split, (vectors, requests) in splits.items():
        assert vectors.dtype == np.float32 and len(vectors) == len(requests)
        path = f"workload-{split}.jsonl"
        write_lines(directory / path, (
            {"query_id": query_id, "vector": vector.tolist(), "requests": filters, **context}
            for vector, (query_id, filters, context) in zip(vectors, requests, strict=True)
        ))
        inputs.append(path)
        split_sizes[split] = len(vectors)
    manifest = {
        "v": 1, "preset": name, "metric": metric, "dimensions": base.shape[1], "base_rows": len(base),
        "splits": split_sizes, "numpy": np.__version__, "sha256": {path: digest(directory / path) for path in inputs},
        **metadata,
    }
    (directory / "dataset.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print(f"{name} with {len(base):,} base rows and {split_sizes} written.", flush=True)
    return manifest


def synthetic_requests(name, split, labels, tags, distances=None):
    filters = [{"slice": "unfiltered"}] + [{"slice": tag, "tag": tag} for tag in tags]
    return [(f"{name}-{split}-{index:04}", filters,
             {"centroid": int(label), **({} if distances is None else {"centroid0_distance": float(distances[index])})})
            for index, label in enumerate(labels)]


def generate(name):
    directory = ROOT / name
    if (directory / "dataset.json").exists():
        return checked(directory)
    if name == "smoke":
        smoke(directory)
        manifest = json.loads((directory / "manifest.json").read_text())
        base = np.load(directory / "base.npy", allow_pickle=False)
        test = np.load(directory / "test.npy", allow_pickle=False)
        with (directory / "base.jsonl").open() as stream:
            tags = [json.loads(line)["tags"] for line in stream]
        with (directory / "test.jsonl").open() as stream:
            labels = [json.loads(line)["cluster"] for line in stream]
        requests = synthetic_requests(name, "test", labels, manifest["mask_cardinalities"])
        return write_dataset(name, base, tags, {"test": (test, requests)}, "l2sq",
                             masks=manifest["mask_cardinalities"], streams=manifest["streams"])
    if name != "scale":
        raise ValueError(name)
    if shutil.disk_usage(".").free < 3 * 2**30:
        raise RuntimeError("The scale preset needs 3 GiB free for inputs and measurement outputs")
    centroids, base, _, tags, masks = construct(100_000, 128)
    splits = {}
    for split, count, seed in (("validation", 500, 243), ("test", 1000, 244)):
        vectors, labels = sample(centroids, count, seed)
        distances = np.square(vectors.astype(np.float64) - centroids[0]).sum(axis=1)
        splits[split] = (vectors, synthetic_requests(name, split, labels, masks, distances))
    return write_dataset(name, base, tags, splits, "l2sq", masks=masks,
                         streams={"centroids": 241, "base": 242, "validation": 243,
                                  "test": 244, "mask_permutations": 245})


if __name__ == "__main__":
    generate(sys.argv[1])

"""Encode BANKING77 locally from verified Parquet files and safetensors weights."""

import json
from collections import Counter, defaultdict

import numpy as np
import pyarrow.parquet as pq
import torch
from sentence_transformers import SentenceTransformer

from bench_data import ROOT, checked, write_dataset
from bench_sources import hugging_face
from fixtures import write_lines
from synthetic import stream


def parquet(path):
    table = pq.read_table(path)
    features = json.loads(table.schema.metadata[b"huggingface"])["info"]["features"]
    return table["text"].to_pylist(), table["label"].to_pylist(), features["label"]["names"]


def normalized(text):
    return " ".join(text.casefold().split())


def main():
    directory = ROOT / "tickets"
    if (directory / "dataset.json").exists():
        return checked(directory)
    paths, pinned = hugging_face()
    train_texts, train_labels, names = parquet(paths["dataset"] / "data/train-00000-of-00001.parquet")
    test_texts, test_labels, test_names = parquet(paths["dataset"] / "data/test-00000-of-00001.parquet")
    assert len(train_texts) == 10003 and len(test_texts) == 3080 and len(names) == 77 and names == test_names
    assert set(train_labels) == set(range(77)) and Counter(test_labels) == {label: 40 for label in range(77)}
    ordered = sorted(names)
    broad = {intent: f"synthetic-broad-{index // 10}" for index, intent in enumerate(ordered)}
    partitions = stream(245).permutation(len(train_texts)) % 10
    test_partitions = stream(246).permutation(len(test_texts)) % 10
    tags = [[names[label], broad[names[label]], f"synthetic-partition-{partitions[i]}"]
            for i, label in enumerate(train_labels)]

    torch.set_num_threads(1)
    torch.set_num_interop_threads(1)
    model = SentenceTransformer(str(paths["model"]), device="cpu", local_files_only=True)
    model.eval()
    with torch.inference_mode():
        print("Encoding 10,003 base tickets on CPU", flush=True)
        base = model.encode(train_texts, batch_size=32, normalize_embeddings=True,
                            show_progress_bar=True, convert_to_numpy=True).astype(np.float32)
        print("Encoding 3,080 query tickets on CPU", flush=True)
        test = model.encode(test_texts, batch_size=32, normalize_embeddings=True,
                            show_progress_bar=True, convert_to_numpy=True).astype(np.float32)
    assert base.shape == (10003, 384) and test.shape == (3080, 384)
    assert np.isfinite(base).all() and np.isfinite(test).all()

    per_intent = defaultdict(list)
    for row, label in enumerate(test_labels):
        per_intent[label].append(row)
    validation = {id_ for ids in per_intent.values() for id_ in ids[:10]}
    assert len(validation) == 770
    training_texts = {normalized(text) for text in train_texts}
    split_entries = {}
    duplicates = {}
    for split in ("validation", "test"):
        ids = [i for i in range(len(test_texts)) if (i in validation) == (split == "validation")]
        requests = []
        for i in ids:
            intent = names[test_labels[i]]
            different = ordered[(ordered.index(intent) + 1) % len(ordered)]
            filters = [
                {"slice": "unfiltered"},
                {"slice": "intent", "tag": intent},
                {"slice": "different_intent", "tag": different},
                {"slice": "partition", "tag": f"synthetic-partition-{test_partitions[i]}"},
                {"slice": "broad", "tag": broad[intent]},
            ]
            requests.append((f"ticket-test-{i:04}", filters, {"intent": intent, "stable_row": i}))
        duplicates[split] = sum(normalized(test_texts[i]) in training_texts for i in ids)
        split_entries[split] = test[ids], requests
    groups = dict(Counter(broad.values()))
    manifest = write_dataset("tickets", base, tags, split_entries, "cosine",
                             sources=pinned, groups=groups, base_text_overlap=duplicates,
                             embedding={"batch_size": 32, "normalize": True, "device": "cpu", "threads": 1,
                                        "torch": torch.__version__, "dimensions": 384})
    # The local metadata is useful for reviewing excerpts. The public example uses IDs.
    write_lines(directory / "base-text.jsonl", ({"id": i, "text": text, "intent": names[train_labels[i]]}
                                               for i, text in enumerate(train_texts)))
    write_lines(directory / "query-text.jsonl", ({"id": f"ticket-test-{i:04}", "text": text,
                                                "intent": names[test_labels[i]]}
                                                 for i, text in enumerate(test_texts)))
    return manifest


if __name__ == "__main__":
    main()

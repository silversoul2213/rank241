import json
from pathlib import Path


def write_lines(path, rows):
    with path.open("w", encoding="utf-8") as stream:
        for row in rows:
            stream.write(json.dumps(row, ensure_ascii=False, separators=(",", ":")) + "\n")


def grid():
    for y in range(100):
        for x in range(100):
            tags = []
            if 45 <= x <= 54 and 45 <= y <= 54:
                tags.append("A")
            if 58 <= x <= 67 and 45 <= y <= 54:
                tags.append("B")
            if x % 10 == 8 and y % 10 == 4:
                tags.append("S")
            yield {"op": "upsert", "id": 100 * y + x, "vector": [x, y], "tags": tags}


def main():
    directory = Path("fixtures")
    directory.mkdir(exist_ok=True)
    write_lines(directory / "tiny.jsonl", [
        {"op": "upsert", "id": 9, "vector": [0, 1], "tags": ["tie"]},
        {"op": "upsert", "id": 3, "vector": [1, 0], "tags": ["tie", "rare"]},
        {"op": "upsert", "id": 2, "vector": [0, 0], "tags": []},
    ])
    write_lines(directory / "grid.jsonl", grid())
    for tag in ("A", "B", "S"):
        query = {"op": "query", "vector": [49.25, 49.375], "tag": tag,
                 "k": 10, "plan": "exact_post", "limit": 40}
        (directory / f"query-{tag.lower()}.json").write_text(json.dumps(query) + "\n", encoding="utf-8")
    write_lines(directory / "ops.jsonl", [
        {"op": "upsert", "id": 10001, "vector": [58, 49], "tags": ["B", "sample"]},
        {"op": "get", "id": 10001},
        {"op": "erase", "id": 10001},
        {"op": "get", "id": 10001},
        {"op": "query", "vector": [49.25, 49.375], "tag": "B", "k": 10,
         "plan": "exact_post", "limit": 40},
        {"op": "query", "vector": [49.25, 49.375], "tag": "B", "k": 10,
         "plan": "graph_post", "limit": 40, "ef_search": 80},
    ])


if __name__ == "__main__":
    main()

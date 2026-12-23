import json
from pathlib import Path


def write_lines(path, rows):
    with path.open("w", encoding="utf-8") as stream:
        for row in rows:
            stream.write(json.dumps(row, ensure_ascii=False, separators=(",", ":")) + "\n")


def main():
    directory = Path("fixtures")
    directory.mkdir(exist_ok=True)
    write_lines(directory / "tiny.jsonl", [
        {"op": "upsert", "id": 9, "vector": [0, 1], "tags": ["tie"]},
        {"op": "upsert", "id": 3, "vector": [1, 0], "tags": ["tie", "rare"]},
        {"op": "upsert", "id": 2, "vector": [0, 0], "tags": []},
    ])


if __name__ == "__main__":
    main()

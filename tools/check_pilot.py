import json
import subprocess
import sys
from pathlib import Path

EXPECTED = """cluster median depth 2630
40 9753 147 0.01938
1000 8252 1477 0.15943
2000 6378 3111 0.33181
spread median depth 959
40 5942 0 0.04058
1000 0 6941 0.96096
2000 0 10000 1.0
"""


def main():
    cli = sys.argv[1]
    assert "Usage: rank241" in subprocess.check_output([cli, "--help"], text=True)
    assert subprocess.check_output([cli, "--version"], text=True).startswith("rank241 ")
    observed = subprocess.check_output(
        [sys.executable, str(Path(__file__).with_name("reference_grid.py"))], text=True
    )
    print(observed, end="")
    assert observed == EXPECTED, "Grid oracle differs from the PRD pilot"
    rows = [json.loads(line) for line in Path("fixtures/tiny.jsonl").read_text().splitlines()]
    assert [row["id"] for row in rows] == [9, 3, 2]
    assert sorted(rows[:2], key=lambda row: (sum(v * v for v in row["vector"]), row["id"]))[0]["id"] == 3
    print("Grid tables, exact cutoff transitions and tiny tie fixture verified.")


if __name__ == "__main__":
    main()

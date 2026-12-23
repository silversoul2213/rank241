import json
import os
import shutil
import subprocess
import tempfile
from html import escape
from pathlib import Path

OUT = Path("artifacts/phase-01")


def find_chrome():
    configured = os.environ.get("CHROME")
    if configured:
        return configured
    return (shutil.which("google-chrome") or shutil.which("chromium") or
            "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome")


def main():
    responses = json.loads((OUT / "cutoff-responses.json").read_text())
    cards = []
    for cutoff in ("240", "241"):
        result = responses[cutoff]
        hits = ", ".join(str(hit["id"]) for hit in result["hits"])
        cards.append(f"""<section><p>Exact global cutoff</p>
<h2>{escape(cutoff)}</h2><p>{result["returned"]} / {result["k"]} returned</p>
<p class="hits">{escape(hits) if hits else "Empty result"}</p>
<p class="work">{result["counters"]["distance_evaluations"]:,} distances evaluated</p>
</section>""")
    eligibility = responses["240"]["eligible_count"]
    with tempfile.TemporaryDirectory(prefix="rank241-capture-") as directory:
        scratch = Path(directory)
        page = scratch / "cutoffs.html"
        page.write_text(f"""<!doctype html><html lang="en"><meta charset="utf-8">
<title>Rank 241 — Exact cutoff evidence</title>
<style>
  * {{ box-sizing: border-box }}
  body {{ background: #f6f2e9; color: #172824; margin: 32px; font: 18px system-ui }}
  h1 {{ font-size: 38px; letter-spacing: -.035em; margin: 6px 0 16px }}
  main {{ display: grid; grid-template-columns: repeat(2, 1fr); gap: 16px }}
  section {{ background: #fffcf5; border: 1px solid #d0c8b8; padding: 14px 22px }}
  p {{ margin: 5px 0 }}
  h2 {{ margin: 4px 0; font-size: 48px; line-height: 1 }}
  .hits {{ color: #236a5d; font: 700 21px ui-monospace, monospace }}
  .work {{ color: #465953; font-size: 15px }}
</style>
<p>Synthetic grid · {eligibility} eligible records</p><h1>One position changes the result</h1>
<main>{"".join(cards)}</main></html>
""", encoding="utf-8")
        target = (OUT / "cutoffs-240-241.png").resolve()
        subprocess.run([
            find_chrome(), "--headless", "--disable-gpu", "--hide-scrollbars",
            "--disable-background-networking", f"--user-data-dir={scratch / 'profile'}",
            "--window-size=940,355", f"--screenshot={target}", page.as_uri(),
        ], check=True, capture_output=True, text=True, timeout=45)
        with target.open("rb") as image:
            assert image.read(8) == b"\x89PNG\r\n\x1a\n"
        print(target.relative_to(Path.cwd()))


if __name__ == "__main__":
    main()

"""Build and audit the allowlisted, offline Rank 241 release artifacts."""

import csv
import hashlib
import json
import re
import shutil
import statistics
import subprocess
import sys
from collections import defaultdict
from html import escape
from html.parser import HTMLParser
from pathlib import Path
from urllib.parse import unquote, urlsplit
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

ASSETS = Path("docs/assets")
PUBLIC = Path("web/public")
DIST = Path("web/dist")
OUT = Path("artifacts/phase-08")
SITE = OUT / "serve/rank241"
EXAMPLES = ("examples/README.md", "examples/grid-b-40.json", "examples/grid-b-repaired.json",
            "examples/grid-audit.jsonl", "examples/score-event.json", "schemas/case-v1.json", "schemas/event-v1.json",
            "docs/trace.md")
EVIDENCE = ("rank-241.webp", "graph-miss.webp", "quality-latency.svg", "depth-cdf.svg",
            "miss-breakdown.svg", "reference.json", "reference-measurements.csv", "grid-sweep.csv", "planner-routing.json")
LICENSES = {
    "ajv": ("8.17.1", "LICENSE"),
    "fast-deep-equal": ("3.1.3", "LICENSE"),
    "fast-uri": ("3.1.9", "LICENSE"),
    "json-schema-traverse": ("1.0.0", "LICENSE"),
    "require-from-string": ("2.0.2", "license"),
}
REPLAYS = ("grid", "graph-grid", "graph-miss", "planner", "tickets")


def load(path):
    return json.loads(Path(path).read_text(encoding="utf-8"))


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def record(path, value):
    path.write_text(json.dumps(value, indent=2, sort_keys=True) + "\n", encoding="utf-8")


def archive(path, root, files):
    with ZipFile(path, "w", compression=ZIP_DEFLATED, compresslevel=9) as output:
        for filename in sorted(files):
            info = ZipInfo(filename)
            info.external_attr = 0o100644 << 16
            output.writestr(info, (root / filename).read_bytes(), compress_type=ZIP_DEFLATED, compresslevel=9)


def implementation_page(path):
    sources = (("search-layer", "src/beam.hpp"), ("compare-lists", "src/debugger.cpp"))
    code = "\n".join(f'<section id="{anchor}"><h2>{filename}</h2><pre><code>'
                     f'{escape(Path(filename).read_text(encoding="utf-8"))}</code></pre></section>'
                     for anchor, filename in sources)
    path.write_text(f'''<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <link rel="icon" href="data:,">
  <link rel="stylesheet" href="style.css">
  <title>Rank 241 native implementation</title>
</head>
<body>
  <a class="skip" href="#main">Skip to implementation</a>
  <header><nav class="frame" aria-label="Project"><a href="../">Rank 241 replay</a>
    <a href="article.html">Walkthrough</a><a href="#search-layer">Graph traversal</a>
    <a href="#compare-lists">Missing-ID comparison</a></nav></header>
  <main class="frame" id="main" tabindex="-1">
    <h1>Native implementation</h1>
    <p>The graph replay records the layer search, then compares its shortlist with the exact ranking.</p>
    {code}
  </main>
</body>
</html>
''', encoding="utf-8")


def prepare():
    guide = PUBLIC / "guide"
    evidence = guide / "evidence"
    licenses = guide / "licenses"
    for directory in (evidence, licenses, PUBLIC / "replays"):
        directory.mkdir(parents=True, exist_ok=True)
    for name in EVIDENCE:
        shutil.copyfile(ASSETS / name, evidence / name)
    for name, (version, notice) in LICENSES.items():
        package = Path("web/node_modules") / name
        assert load(package / "package.json")["version"] == version, name
        shutil.copyfile(package / notice, licenses / f"{name}.txt")
    tickets = PUBLIC / "replays/tickets.json"
    if not tickets.exists():
        shutil.copyfile(ASSETS / "ticket-replay.json", tickets)
    implementation_page(guide / "implementation.html")
    archive(guide / "synthetic-cases.zip", Path.cwd(), EXAMPLES)


def site_members():
    required = {"index.html", "guide/article.html", "guide/cases.html", "guide/attribution.html",
                "guide/style.css", "guide/implementation.html", "guide/synthetic-cases.zip"}
    required.update(f"replays/{name}.json" for name in REPLAYS)
    required.update(f"guide/evidence/{name}" for name in EVIDENCE)
    required.update(f"guide/licenses/{name}.txt" for name in LICENSES)
    members = {path.relative_to(DIST).as_posix() for path in DIST.rglob("*") if path.is_file()}
    assert required <= members, sorted(required - members)
    script = re.compile(r"assets/(index|graph|graph-replay|planner-replay|ticket-replay)-[\w-]+\.(js|css)")
    assert all(script.fullmatch(name) for name in members - required), sorted(members - required)
    assert all(not (DIST / name).is_symlink() for name in members)
    return sorted(members)


def pack_site():
    files = site_members()
    if SITE.exists():
        shutil.rmtree(SITE)
    for name in files:
        path = SITE / name
        path.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(DIST / name, path)
    # The article and gallery carry one cited reference run on every host.
    shutil.copyfile(ASSETS / "ticket-replay.json", SITE / "replays/tickets.json")
    path = OUT / "rank241-static.zip"
    archive(path, SITE, files)
    assert path.stat().st_size <= 750 * 1024
    record(OUT / "site-manifest.json", {"zip_bytes": path.stat().st_size, "zip_sha256": digest(path), "files": {
        name: digest(SITE / name) for name in files}, "reference_report": load(ASSETS / "reference.json")["id"]})
    print(f"{len(files)} allowlisted static files, {path.stat().st_size:,} ZIP bytes at {path}")


class Links(HTMLParser):
    def __init__(self):
        super().__init__()
        self.links = []
        self.ids = set()

    def handle_starttag(self, tag, attributes):
        for name, target in attributes:
            if name in ("href", "src") and target:
                self.links.append(target)
            if name == "id":
                self.ids.add(target)
        if tag == "img":
            assert dict(attributes).get("alt"), attributes


def verify_site_links(files):
    parsers = {}
    for name in files:
        if name.endswith(".html"):
            parser = Links()
            parser.feed((SITE / name).read_text(encoding="utf-8"))
            parsers[(SITE / name).resolve()] = parser
    hosts = {"creativecommons.org", "github.com", "huggingface.co"}
    for path, parser in parsers.items():
        for link in parser.links:
            parts = urlsplit(link)
            if parts.scheme == "data":
                continue
            if parts.scheme == "https":
                assert parts.hostname in hosts, link
                continue
            assert not parts.scheme and not parts.netloc and not parts.path.startswith("/"), (path, link)
            target = (path.parent / unquote(parts.path)).resolve() if parts.path else path
            if target.is_dir():
                target /= "index.html"
            assert target.is_relative_to(SITE.resolve()) and target.is_file(), (path, link)
            if parts.fragment and "=" not in parts.fragment:
                assert parts.fragment in parsers[target].ids, (path, link)


def verify_markdown_links():
    candidates = [Path(name) for name in subprocess.check_output(("git", "ls-files", "-z"), text=True).split("\0")
                  if name.endswith(".md")]
    for path in candidates:
        for link in re.findall(r"(?<!!)\]\(([^\s)]+)\)", path.read_text(encoding="utf-8")):
            parts = urlsplit(link)
            if parts.path and not parts.scheme:
                assert (path.parent / unquote(parts.path)).exists(), (path, link)


def verify_claims():
    ref = load(ASSETS / "reference.json")
    assert digest(ASSETS / "grid-sweep.csv") == digest("artifacts/phase-01/grid-sweep.csv")
    for name, sha in ref["sha256"].items():
        assert digest(ASSETS / name) == sha, name
    ticket = load(ASSETS / "ticket-replay.json")
    rows = defaultdict(list)
    with (ASSETS / "reference-measurements.csv").open(newline="") as source:
        for row in csv.DictReader(source):
            rows[row["run_id"], row["slice"], row["cell"]].append(row)
    for entry in ref["primary"]:
        for plan in ("exact", "static", "adaptive"):
            run_id = entry["exact_run"] if plan == "exact" else entry["native"]
            cell = "exact_filtered" if plan == "exact" else plan
            passes = sorted(rows[run_id, entry["slice"], cell], key=lambda row: int(row["pass"]))
            assert [int(row["pass"]) for row in passes] == [0, 1, 2]
            point = entry[plan]
            assert [int(row["n"]) for row in passes] == point["n"]
            assert statistics.median(int(row["p95_ns"]) for row in passes) == point["p95_ns"]
            assert statistics.mean(float(row["mean_recall"]) for row in passes) == point["mean_recall"]
            assert min(float(row["mean_fill"]) for row in passes) == point["fill"]
    ticket_rows = rows[ticket["run_id"], "broad", "graph_post"]
    assert len(ticket_rows) == 3 and all(int(row["n"]) == ticket["n"] for row in ticket_rows)
    assert all(round(int(row["n"]) * (1 - float(row["full_rate"]))) == ticket["underfilled"] for row in ticket_rows)
    assert sum(row["changed"] for row in ref["primary_routing"]) == 0
    article = (PUBLIC / "guide/article.html").read_text(encoding="utf-8")
    readme = Path("README.md").read_text(encoding="utf-8")
    routing = load(ASSETS / "planner-routing.json")
    assert routing["reference_report"] == ref["id"]
    reference = {row["run_id"]: row for row in ref["primary_routing"]}
    assert {row["run_id"] for row in routing["runs"]} == reference.keys()
    assert len(routing["runs"]) == len(reference)
    for row in routing["runs"]:
        saved = reference[row["run_id"]]
        assert row["preset"] == saved["preset"] and row["seed"] == saved["seed"]
        assert sum(row["stages"].values()) == saved["queries"]
        assert row["route_changes"] == row["work_changes"] == saved["changed"]
    decisions = sum(row["stages"]["yield_decision"] for row in routing["runs"])
    assert f"{decisions:,}" in article and f"{decisions:,}" in readme
    for entry in (entry for entry in ref["primary"] if entry["seed"] == 241):
        for plan in ("exact", "static", "adaptive"):
            value = f"{entry[plan]['p95_ns'] / 1e6:.3f}"
            assert value in article and (plan != "exact" or value in readme)
    reference_run = Path("artifacts/phase-07/report") / ref["id"]
    if reference_run.is_dir():
        for name, sha in ref["sha256"].items():
            if name != "ticket-replay.json":
                assert digest(reference_run / name) == sha, name
        regenerated = load(reference_run / "ticket-replay.json")
        native_case = load(reference_run / "ticket-case/case.json")
        # The local case digest includes the source revision. The curated export keeps its original ID.
        assert regenerated.pop("case_id") == native_case["case_id"]
        assert regenerated == {key: value for key, value in ticket.items() if key != "case_id"}


def verify_examples():
    base = ("build/release/rank241",)
    output = OUT / "example-checks"
    output.mkdir(exist_ok=True)
    for name, request, mode, status in (("cutoff", "grid-b-40", "replay", 0),
                                        ("should-fail", "grid-b-40", "quality", 4),
                                        ("repaired", "grid-b-repaired", "quality", 0)):
        case = output / name
        subprocess.run((*base, "explain", "--fixture", "grid", "--request", f"examples/{request}.json",
                        "--out", str(case), "--assert", mode), check=True, stdout=subprocess.DEVNULL)
        checked = subprocess.run((*base, "check", "--fixture", "grid", "--case", str(case)),
                                 capture_output=True, text=True)
        assert checked.returncode == status, (checked.stdout, checked.stderr)
        authored = load(case / "case.json")
        record(output / f"{name}.json", {"exit": status, "case_id": authored["case_id"], "digest": authored["digest"]})
    event = load("examples/score-event.json")
    events = (Path("artifacts/phase-04/graph-grid/events.jsonl").read_text().splitlines())
    assert event == json.loads(events[event["seq"] - 1])
    audit = output / "audit"
    subprocess.run((*base, "audit", "--fixture", "grid", "--input", "examples/grid-audit.jsonl",
                    "--out", str(audit)), check=True, stdout=subprocess.DEVNULL)
    external, cutoff, repaired = (json.loads(row) for row in (audit / "audit.jsonl").read_text().splitlines())
    assert not external["verified"] and external["actual_external_cause"] == "unknown" and external["replay_command"]
    assert cutoff["fill"] == cutoff["recall"] == 0 and cutoff["exact_depth"] == 300
    assert repaired["fill"] == repaired["recall"] == 1


def verify_media():
    expected = {"main-desktop.mp4", "loop-desktop.mp4", "main-portrait.mp4", "loop-portrait.mp4",
                "poster-desktop.png", "poster-portrait.png", "main.vtt", "loop.vtt", "transcript.md"}
    path = OUT / "rank241-media.zip"
    manifest = load(OUT / "media-manifest.json")
    assert digest(path) == manifest["zip_sha256"]
    with ZipFile(path) as bundle:
        assert set(bundle.namelist()) == expected == set(manifest["files"])
        for name, sha in manifest["files"].items():
            assert hashlib.sha256(bundle.read(name)).hexdigest() == sha


def verify():
    listing = load(OUT / "site-manifest.json")
    verify_site_links(listing["files"])
    verify_markdown_links()
    verify_claims()
    verify_examples()
    verify_media()
    with ZipFile(OUT / "rank241-static.zip") as bundle, ZipFile(SITE / "guide/synthetic-cases.zip") as fixtures:
        assert set(bundle.namelist()) == set(listing["files"])
        assert set(fixtures.namelist()) == set(EXAMPLES)
        for name, sha in listing["files"].items():
            assert hashlib.sha256(bundle.read(name)).hexdigest() == sha
        for name in EXAMPLES:
            assert fixtures.read(name) == Path(name).read_bytes()
    with Path("third_party/dependencies.sha256").open() as source:
        for line in source:
            sha, filename = line.split()
            assert digest(filename) == sha
    assert "Proposed project license" in Path("docs/LICENSE.proposed.txt").read_text()
    assert Path("CITATION.cff").read_text().startswith("cff-version: 1.2.0")
    print("Verified release links, reference claims, native case digests, notices and archive contents.")


if __name__ == "__main__":
    {"prepare": prepare, "pack-site": pack_site, "verify": verify}[sys.argv[1]]()

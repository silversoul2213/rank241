# Rank 241

**100 records match. Why did search return zero?**

Rank 241 is an embedded C++20 vector database and query debugger that shows where a filtered search lost its nearest matches.

![Synthetic grid replay with 100 eligible points, 40 retained candidates and ten empty result slots](docs/assets/opening.webp)

## Try it locally

From the repository root, use a C++20 compiler, GNU Make and CPython 3.12.

```sh
make setup-core
make build fixtures
build/release/rank241 query --fixture grid --request examples/grid-b-40.json
```

The query reports `eligible_count: 100`, `returned: 0` and `hits: []`. The exact
scan scores all 10,000 grid points and retains the closest 40 before filtering.
The first eligible record, ID `4958`, is rank 241. ID `5059` fills the tenth
slot at rank 300. [Independent grid check](docs/evidence/01.md)

For the browser replay, use Node 20.20.0 after the core setup.

```sh
npm --prefix web ci --no-fund --no-audit
make release-preview
```

Open [the local replay](http://127.0.0.1:4174/rank241/). Choose **Find first
match**, then **Filter first** to score the 100 eligible points and recover the
exact ten. The initial setup installs dependencies and compiles C++. Once the
preview is up, the controls replay the exported data in the browser.
[Setup and browser test requirements](docs/deploy.md)

## Audit a missed result

```sh
build/release/rank241 audit --fixture grid --input examples/grid-audit.jsonl --out out/grid-audit
```

The three public requests show an unverified external result, a local cutoff
with recall and fill `0`, and a filter-first repair with recall and fill `1`.
Read `out/grid-audit/audit.jsonl` for the exact depth and replay commands.
[Sample input](examples/grid-audit.jsonl) · [Fail a quality check and verify the repair](examples/README.md)

- [Read the HNSW search loop](src/beam.hpp#L30) and [missed-ID comparison](src/debugger.cpp#L65).
- [Read the WAL recovery test](tools/check_storage.py#L103) and [storage format](docs/format.md#recovery).
- [Read the measurement report](docs/evidence/07.md#launch-routing-audit) and [frozen evaluation method](docs/method.md).

## What the measurements showed

On two held-out slices on an Apple M1, exact postings had lower median-pass
p95 than both retry policies. The shared exact measurements were **1.969 ms**
on the clustered synthetic slice and **0.430 ms** on BANKING77 broad tags,
with recall@10 of 1.000 on both. The adaptive yield rule ran on 4,979
query-and-seed pairs and changed zero routes. The frozen initial shortlist
was too short for its estimate to cross either fallback threshold. In a
separate smoke trace, HNSW filled all ten slots while missing exact rank nine.
[Pass-level rows](docs/assets/reference-measurements.csv) · [Failure cases](docs/failures.md)

## Scope and limitations

The project implements distance scoring, top-k, postings, HNSW, planner
retries, trace comparisons, WAL framing and recovery in C++20. The CLI uses
vendored nlohmann/json. NumPy checks exact results independently, Playwright
tests the static replay, and the native evaluation builds hnswlib separately.
Sentence Transformers supplies offline BANKING77 embeddings.
[Dependencies and notices](docs/THIRD_PARTY_NOTICES.md) · [Dataset attribution](docs/data.md)

Each collection uses one process, one dimension and metric, and RAM-resident
vectors. Reopening rebuilds the graph in canonical live-ID order and can
change approximate results. The recovery tests exercise process death on APFS.
Power-loss durability is unmeasured. The benchmark measures agreement with
exact filtered neighbors on its recorded inputs.
[Graph design](docs/hnsw.md) · [Storage scope](docs/format.md) · [Trace format](docs/trace.md)

The native Release checks run on macOS arm64. The ASan and UBSan checks use
Ubuntu 24.04 arm64 with Clang 18. The GitHub workflow also configures a Linux
x86_64 build. [Platform evidence](docs/evidence/05.md) · [CI workflow](.github/workflows/native.yml)

Somil Agrawal designed the experiment and commissioned implementation with
Codex assistance. Share feedback with a synthetic reproduction.
[Contributing](CONTRIBUTING.md) · [GitHub profile](https://github.com/silversoul2213) · [Citation](CITATION.cff)

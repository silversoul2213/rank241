# Rank 241 · Why did search return zero when 100 records matched?

[![The exact replay at L=40 shows a 100-point offset cluster and ten empty result slots](docs/assets/opening.webp)](http://127.0.0.1:4173/#filter=B&cutoff=40&plan=exact_post)

Rank 241 is an embedded C++20 vector database and query debugger. The still
opens the replay on your machine once the loopback preview is running.
[Local preview and static download](docs/deploy.md)

## Try it locally

Use a C++20 compiler, GNU Make, CPython 3.12 and Node 20.20.0.

```sh
make doctor
make setup-core
make build fixtures test
make setup-web
make demo
```

Open the printed URL. Choose **Find first match** to go from zero at 240 to
ID 4958 at 241. At 300 the last slot fills with ID 5059. Choose **Filter first**
to get the exact ten directly from the posting list.
[Geometry and independent verification](docs/evidence/01.md)

Run the original request from the repository root.

```sh
build/release/rank241 query --fixture grid --request fixtures/query-b.json
```

The request uses query `[49.25,49.375]`, tag B, squared L2, k=10 and L=40.
It returns `hits: []` with `eligible_count: 100`. At L=300 the ordered IDs are
`4958, 5058, 4858, 5158, 4758, 5258, 4658, 5358, 4959, 5059`.
[Exact counts and ranks](docs/evidence/01.md)

- [Read the graph code](src/hnsw.cpp) and follow the [construction and query walkthrough](docs/hnsw.md).
- [Crash the database](docs/format.md) with `make crash-demo` and follow the bytes across recovery.
- [Audit your own results](examples/README.md) with a synthetic case, a deliberately failing quality check and its repair.
- [Reproduce the benchmarks](docs/method.md) with the frozen selection and independent oracle.

## What the measurements showed

![Measured recall@10 versus p95 query latency on held-out scale and BANKING77 workloads](docs/assets/quality-latency.svg)

On the Apple M1 reference runs, exact postings had the lowest median-pass p95
on the clustered scale and broad BANKING77 slices. At seed 241 the corresponding
p95 values were 1.969 ms and 0.430 ms with recall 1.000. Adaptive and static
produced the same IDs and work counters on the primary slices. The largest
paired adaptive slowdown had equal work for both policies, so timing alone
cannot explain it. A separate bounded synthetic case shows adaptive choosing
the costlier path. [Held-out evidence](docs/evidence/07.md) · [Failure cases](docs/failures.md)
· [Reference pass rows](docs/assets/reference-measurements.csv)

## Scope

The native engine implements exact scans, tag postings, HNSW, planner retries
and a checksummed write-ahead log. Each collection uses one local writer, one
dimension and metric, and RAM-resident vectors. Reopening rebuilds the graph
in canonical live ID order. Use the same build and fingerprint for strict
trace replay. The benchmark baseline uses hnswlib in its own executable.
[Storage guarantees](docs/format.md) · [Graph](docs/hnsw.md) · [Trace format](docs/trace.md)

Native Release was verified on macOS arm64 and the sanitizer suite on Linux
arm64. CI also targets Linux x86_64. The crash suite checks process death on
local APFS. The measured workloads establish retrieval fidelity within supplied
tags. [Platform coverage](docs/evidence/05.md) · [Data and attribution](docs/data.md)

Somil Agrawal designed the experiment and commissioned implementation with
Codex assistance. Feedback can use a synthetic reproduction or the author's GitHub profile.
[Contributing](CONTRIBUTING.md) · [GitHub](https://github.com/silversoul2213)
· [Citation](CITATION.cff) · [Third-party notices](docs/THIRD_PARTY_NOTICES.md)
· [Status](STATUS.md)

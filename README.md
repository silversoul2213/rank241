# Rank 241

Why did search return zero when 100 records matched?

Rank 241 is a C++20 experiment in filtered vector retrieval. It compares a global shortlist with exact search over eligible IDs, using an independent grid oracle to make the difference reproducible.

## Core setup

Use a C++20 compiler (Apple Clang 17 or the GCC on Ubuntu 24.04), GNU Make and CPython 3.12. The project uses CMake 3.31.6 and NumPy 2.2.6 in a local environment. The optional web workflow targets Node 20.20.0.

```sh
make doctor
make setup-core
make build
make fixtures
make test
make gate-0
```

Budget 250 MiB for the core environment, native builds and synthetic fixtures. Initial setup needs PyPI access and downloads about 55 MB of wheels. Once installed, native builds and the grid check work offline. To provision offline, first use `python3.12 -m pip download --require-hashes --only-binary=:all: -r tools/core.lock -d wheelhouse` on the target platform, then set `PIP_NO_INDEX=1 PIP_FIND_LINKS=wheelhouse` for `make setup-core`.

With system CMake 3.21 or newer, a native-only build works with `cmake --preset release` and `cmake --build --preset release`. The `sanitize` preset runs AddressSanitizer and UndefinedBehaviorSanitizer in Linux CI. Apple Clang 17 on the tested macOS 27 host hangs during AddressSanitizer startup. [LLVM issue](https://github.com/llvm/llvm-project/issues/200447)

See [status](STATUS.md), [design decisions](docs/decisions.md) and [references](docs/references.md).

## Exact search from the CLI

```sh
make gate-1
build/release/rank241 query --dim 2 --input fixtures/grid.jsonl --request fixtures/query-b.json
build/release/rank241 explain --dim 2 --input fixtures/grid.jsonl --request fixtures/query-b.json --out out/grid-b
build/release/rank241 batch --dim 2 --input fixtures/ops.jsonl
```

The query scores the whole grid and filters the closest 40. The explanation includes the first eligible ID and the global depth required to return all ten. Read `out/grid-b/explanation.txt` for the short version. The in-memory commands accept JSON Lines row input and keep vectors local.

## Local replay

With [core setup](#core-setup) complete and Node 20.20.0 active, run

```sh
make setup-web
make demo
```

Open the loopback URL printed by the preview. Press **Find first match** or use the range input to step from 240 to 241. **Filter first** switches to the exact posting scan. The demo uses a baked native ranking, with network access needed only for initial setup. The browser automation downloads Chromium on first setup if it has not already been cached. Budget 400 MiB for the web tools and browser cache.

Run `make gate-2` for the production browser tests. Serve `web/dist` with a local static server for an offline preview after building.

## Graph smoke check

Run `make gate-3` for the native HNSW tests and the unfiltered synthetic recall curve. It also reruns the earlier gates. On the tested macOS host the sanitizer step uses a local Ubuntu Clang container. Start your local Docker runtime before the gate on that host. Use `make sanitize-test SANITIZER=local` with a working local sanitizer toolchain. [Graph design](docs/hnsw.md), [smoke evidence](docs/evidence/03.md)

## Inspect a miss

```sh
make fixtures
build/release/rank241 explain --fixture grid --request fixtures/query-b.json --out out/exact-b
build/release/rank241 check --fixture grid --case out/exact-b
```

Run `make gate-4` to generate the native graph traces and test both regression modes. In `make demo`, select **How the graph searched** to inspect one cutoff failure and one measured shortlist miss. [Trace format](docs/trace.md), [debugger evidence](docs/evidence/04.md)

## Durable local database

```sh
build/release/rank241 init --db out/example --dim 2 --metric l2sq --seed 241
build/release/rank241 load --db out/example --input fixtures/grid.jsonl
build/release/rank241 get --db out/example --id 4958
build/release/rank241 query --db out/example --request fixtures/query-b.json
build/release/rank241 explain --db out/example --request fixtures/query-b.json --out out/durable-b
build/release/rank241 check --db out/example --case out/durable-b
build/release/rank241 checkpoint --db out/example
```

Persistent commands hold an exclusive directory lock. The load syncs each mutation. Use `batch --db out/example --input fixtures/ops.jsonl` to share one reopen across several operations. Use `make crash-demo` to compare interruption during an append with interruption after sync. [Storage format](docs/format.md)

Query requests can select `expand`, `static` or `adaptive`. The optional `planner` object accepts `threshold`, `max_limit` and `max_attempts`. Defaults are 256, 1,280 and six graph calls. The starting cutoff defaults to four times k. The replay's **Compare planner work** control shows every measured native attempt and exact fallback. [Planner evidence](docs/evidence/06.md)

## Reproduce the evaluation

```sh
make setup-bench
make data-smoke
make bench-smoke
make data-scale
make data-tickets
make tune
make bench-final
make report
```

The Apple arm64 setup downloads about 160 MB of Python wheels and about 95 MB of public model and dataset files. Allocate several GiB for the isolated environment and raw observations. The benchmark timings and plots are generated locally. The smoke preset is the small option. Run `make gate-7` to verify the saved outputs and replay. [Method](docs/method.md), [data and attribution](docs/data.md)

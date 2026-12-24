.DEFAULT_GOAL := help

PYTHON ?= python3.12
CORE_PYTHON := .venv/bin/python
CMAKE ?= $(if $(wildcard .venv/bin/cmake),.venv/bin/cmake,cmake)
CTEST ?= $(if $(wildcard .venv/bin/ctest),.venv/bin/ctest,ctest)
CLI := build/release/rank241
DEMO_PORT ?= 4173
SANITIZER ?= auto
BENCH_PYTHON := .venv-bench/bin/python

.PHONY: help doctor setup-core build test fixtures gate-0 gate-1 capture-exact
.PHONY: setup-web web-bundle web-build demo gate-2
.PHONY: sanitize-test gate-3 gate-4
.PHONY: crash-demo gate-5 gate-6
.PHONY: setup-bench bench-build data-smoke data-scale data-tickets
.PHONY: bench-smoke tune bench-final report gate-7
.PHONY: release-site release-preview release-media gate-8 verify-all
RELEASE_PORT := 4174

help:
	@printf '%s\n' \
	  'make doctor      Inspect the local tools and available disk space' \
	  'make setup-core  Create .venv and install locked wheels (~55 MB download)' \
	  'make build       Build the C++20 engine and CLI' \
	  'make fixtures    Generate local synthetic inputs' \
	  'make test        Run the fast native checks' \
	  'make gate-0      Build and independently reproduce the grid pilot (seconds)' \
	  'make gate-1      Verify exact CLI, mutations and both native grid sweeps (seconds)' \
	  'make capture-exact  Capture the verified 240/241 CLI responses with Chrome' \
	  'make setup-web   Install locked tools and Chromium (~200 MB first download)' \
	  'make demo       Build and serve the static replay on the loopback interface' \
	  'make gate-2     Verify the production replay and capture three viewports' \
	  'make gate-3     Verify graph invariants, sanitizers and the smoke recall curve' \
	  'make gate-4     Verify missing-ID evidence, local audits, cases and graph playback' \
	  'make gate-5     Exercise durable files, interrupted writes and checkpoint recovery' \
	  'make crash-demo Run the two short synchronized recovery examples' \
	  'make gate-6     Check planner fill, bounded retries and native work playback' \
	  'make setup-bench Install local embedding wheels (~160 MB on Apple arm64)' \
	  'make data-smoke Prepare the small synthetic benchmark (seconds)' \
	  'make data-scale Prepare 100,000 synthetic base vectors (seconds)' \
	  'make data-tickets Encode BANKING77 on CPU (~95 MB model download)' \
	  'make bench-smoke Run the small native comparison (seconds)' \
	  'make tune       Freeze a shared policy from validation (minutes)' \
	  'make bench-final Run the frozen three-seed evaluation (minutes)' \
	  'make report     Write the measured charts, report and ticket replay' \
	  'make gate-7     Rebuild evaluation summaries from native observations' \
	  'make release-preview Serve the packaged site locally at /rank241/' \
	  'make gate-8     Check packaged links, cases, browser recordings and content' \
	  'make verify-all Run all gates and test the quickstart in a fresh checkout'

doctor:
	$(PYTHON) tools/doctor.py

setup-core:
	$(PYTHON) -m venv .venv
	$(CORE_PYTHON) -m pip install --only-binary=:all: --require-hashes -r tools/core.lock

build:
	$(CMAKE) --preset release
	$(CMAKE) --build --preset release --parallel 2

test: build
	$(CTEST) --preset release

fixtures:
	$(PYTHON) tools/fixtures.py

gate-0: test fixtures
	$(CORE_PYTHON) tools/check_pilot.py $(CLI)

gate-1: gate-0
	$(CORE_PYTHON) tools/check_exact.py $(CLI)

capture-exact:
	$(PYTHON) tools/capture_exact.py

setup-web:
	npm --prefix web ci --no-fund --no-audit
	npm --prefix web exec -- playwright install chromium

web-bundle:
	mkdir -p web/public/replays
	cp artifacts/phase-01/grid-replay.json web/public/replays/grid.json
	$(PYTHON) tools/release.py prepare
	npm --prefix web run build

web-build: build fixtures
	$(CORE_PYTHON) tools/check_exact.py $(CLI) --replay-only
	$(CORE_PYTHON) tools/debug_fixtures.py $(CLI)
	$(CORE_PYTHON) tools/check_planner.py $(CLI)
	$(MAKE) web-bundle

demo: web-build
	npm --prefix web run preview -- --host 127.0.0.1 --port $(DEMO_PORT) --strictPort

gate-2: gate-1
	$(MAKE) web-bundle
	npm --prefix web test -- tests/replay.spec.ts

sanitize-test:
	sh tools/sanitize.sh $(SANITIZER) "$(CMAKE)" "$(CTEST)"

gate-3: gate-2
	$(MAKE) sanitize-test
	$(CORE_PYTHON) tools/synthetic.py
	$(CORE_PYTHON) tools/check_graph.py $(CLI)

gate-4: gate-3
	$(CORE_PYTHON) tools/check_debugger.py $(CLI)
	$(MAKE) web-bundle
	npm --prefix web test -- tests/graph.spec.ts

gate-5: gate-4
	$(CORE_PYTHON) tools/check_storage.py $(CLI)

gate-6: gate-5
	$(CORE_PYTHON) tools/check_planner.py $(CLI)
	$(MAKE) web-bundle
	npm --prefix web test -- tests/planner.spec.ts

crash-demo: build
	$(CORE_PYTHON) tools/check_storage.py $(CLI) --demo

setup-bench:
	sh tools/setup_bench.sh "$(PYTHON)"
	$(PYTHON) tools/bench_sources.py hnswlib

bench-build:
	$(PYTHON) tools/bench_sources.py hnswlib
	$(CMAKE) --preset benchmark
	$(CMAKE) --build --preset benchmark --parallel 2

data-smoke:
	$(CORE_PYTHON) tools/bench_data.py smoke

data-scale:
	$(CORE_PYTHON) tools/bench_data.py scale

data-tickets:
	HF_HUB_OFFLINE=1 TOKENIZERS_PARALLELISM=false $(BENCH_PYTHON) tools/data_tickets.py

bench-smoke: bench-build data-smoke
	$(CORE_PYTHON) tools/bench_runs.py smoke

tune: bench-build data-smoke data-scale data-tickets
	$(CORE_PYTHON) tools/bench_runs.py tune

bench-final: tune
	$(CORE_PYTHON) tools/bench_runs.py final

report:
	$(BENCH_PYTHON) tools/bench_report.py

gate-7: gate-6
	$(MAKE) bench-final
	$(BENCH_PYTHON) tools/bench_report.py --verify
	$(MAKE) web-bundle
	npm --prefix web test -- tests/tickets.spec.ts

release-site: web-build
	$(PYTHON) tools/release.py pack-site

release-preview: release-site
	$(PYTHON) -m http.server $(RELEASE_PORT) --bind 127.0.0.1 --directory artifacts/phase-08/serve

release-media:
	npm --prefix web test -- --config release.config.ts tests/record.spec.ts
	$(PYTHON) tools/release_media.py

gate-8: gate-7
	$(MAKE) release-site
	npm --prefix web test -- --config release.config.ts tests/release.spec.ts
	$(MAKE) release-media
	$(PYTHON) tools/release.py verify

verify-all: gate-8
	sh tools/clean_release.sh

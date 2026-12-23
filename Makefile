.DEFAULT_GOAL := help

PYTHON ?= python3.12
CORE_PYTHON := .venv/bin/python
CMAKE ?= $(if $(wildcard .venv/bin/cmake),.venv/bin/cmake,cmake)
CTEST ?= $(if $(wildcard .venv/bin/ctest),.venv/bin/ctest,ctest)
CLI := build/release/rank241

.PHONY: help doctor setup-core build test fixtures gate-0 gate-1 capture-exact

help:
	@printf '%s\n' \
	  'make doctor      Inspect the local tools and available disk space' \
	  'make setup-core  Create .venv and install locked wheels (~55 MB download)' \
	  'make build       Build the C++20 engine and CLI' \
	  'make fixtures    Generate local synthetic inputs' \
	  'make test        Run the fast native checks' \
	  'make gate-0      Build and independently reproduce the grid pilot (seconds)' \
	  'make gate-1      Verify exact CLI, mutations and both native grid sweeps (seconds)' \
	  'make capture-exact  Capture the verified 240/241 CLI responses with Chrome'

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

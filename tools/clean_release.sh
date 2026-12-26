#!/bin/sh
set -eu

root=$(pwd -P)
verified="$root/artifacts/phase-08"
scratch=$(mktemp -d "${TMPDIR:-/tmp}/rank241-clean.XXXXXXXX")
trap 'rm -rf "$scratch"' EXIT
checkout="$scratch/Rank 241 clean checkout"

git clone --quiet --local --no-hardlinks "$root" "$checkout"
cd "$checkout"
test -z "$(git ls-files -- Rank241_PRD.md Rank241_Launch_Review.md drafts data artifacts .venv .venv-bench)"
{
    printf 'Fresh local clone at %s\n' "$checkout"
    git rev-parse HEAD
    time -p make doctor setup-core build fixtures test
    time -p build/release/rank241 query --fixture grid --request examples/grid-b-40.json > "$scratch/grid.json"
    .venv/bin/python -c 'import json, sys
with open(sys.argv[1]) as result:
    query = json.load(result)
assert query["eligible_count"] == 100 and query["returned"] == 0 and query["hits"] == []' "$scratch/grid.json"
    time -p npm --prefix web ci --no-fund --no-audit
    npm --prefix web exec -- playwright install chromium
    time -p make release-site
    .venv/bin/python tools/check_pilot.py build/release/rank241
    npm --prefix web test -- tests/replay.spec.ts tests/graph.spec.ts tests/planner.spec.ts tests/tickets.spec.ts
    npm --prefix web test -- --config release.config.ts tests/release.spec.ts
} > "$verified/clean-checkout.log" 2>&1 || {
    cat "$verified/clean-checkout.log"
    exit 1
}
printf 'Verified the fresh quickstart, grid pilot and browser replay in a path with spaces.\n'

#!/bin/sh
set -eu

root=$(pwd -P)
verified="$root/artifacts/phase-08"
scratch=$(mktemp -d "${TMPDIR:-/tmp}/rank241-clean.XXXXXXXX")
trap 'rm -rf "$scratch"' EXIT
checkout="$scratch/Rank 241 clean checkout"

git clone --quiet --local --no-hardlinks "$root" "$checkout"
cd "$checkout"
test -z "$(git ls-files -- Rank241_PRD.md drafts data artifacts .venv .venv-bench)"
{
    printf 'Fresh local clone at %s\n' "$checkout"
    git rev-parse HEAD
    make doctor setup-core build fixtures test setup-web web-build
    .venv/bin/python tools/check_pilot.py build/release/rank241
    npm --prefix web test -- tests/replay.spec.ts tests/graph.spec.ts tests/tickets.spec.ts
} > "$verified/clean-checkout.log" 2>&1 || {
    cat "$verified/clean-checkout.log"
    exit 1
}
printf 'Verified the fresh quickstart, grid pilot and browser replay in a path with spaces.\n'

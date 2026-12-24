# Reproduce a synthetic miss

Run from the repository root after `make build fixtures`.

```sh
build/release/rank241 explain --fixture grid --request examples/grid-b-40.json --out out/cutoff
build/release/rank241 check --fixture grid --case out/cutoff
build/release/rank241 explain --fixture grid --request examples/grid-b-40.json --out out/cutoff-quality --assert quality
build/release/rank241 check --fixture grid --case out/cutoff-quality
build/release/rank241 explain --fixture grid --request examples/grid-b-repaired.json --out out/repaired --assert quality
build/release/rank241 check --fixture grid --case out/repaired
```

Replay preserves the empty answer. The fourth command exits 4 because recall
and fill are both zero. The repaired quality check exits 0 and returns ID 4958
first and ID 5059 tenth. [Case format](../docs/trace.md)

## Audit a query on your own machine

```sh
build/release/rank241 audit --fixture grid --input examples/grid-audit.jsonl --out out/grid-audit
make crash-demo
```

The first input row records an observed empty result. With no external snapshot
or candidate history, the audit leaves the external cause unknown and emits a
local rerun. The second row measures native plans. Read `out/grid-audit/audit.jsonl`
and use the emitted reproduction command. For your own dataset, use the `--db`
option with a local database and supply a matching snapshot manifest for any
external comparison. [Audit fields](../docs/trace.md)

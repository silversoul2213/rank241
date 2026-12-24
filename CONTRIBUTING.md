# Contributing

Reproduce a failure with the smallest synthetic fixture you can share. Include
the exact build revision and query configuration, observed IDs, expected IDs
and the shell command that produces them. Keep application records, vectors,
query text and other private inputs on your machine.

Use `make gate-1` for exact or input changes, `make gate-4` for debugger changes,
`make gate-5` for recovery changes and `make gate-6` for planner changes.
Use the [evaluation method](docs/method.md) when changing the comparison.
[Synthetic report template](.github/ISSUE_TEMPLATE/synthetic-regression.md)

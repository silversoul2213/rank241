# Rank 241 status

| Phase | Status | Evidence path | Last verified command | Known limitation | Next command |
|---|---|---|---|---|---|
| 0 · Project | Verified | [Evidence](docs/evidence/00.md) · [Learning](docs/learn/00.md) | `make gate-0` | Local Apple ASan runtime hangs before main. Linux CI configured. | `make gate-0` |
| 1 · Exact | In progress | | | Native exact search and differential checks pending | `make gate-1` once implemented |
| 2 · Demo | Pending | | | Waiting on gate 1 | `make gate-2` |
| 3 · HNSW | Pending | | | Waiting on gate 2 | `make gate-3` |
| 4 · Debugger | Pending | | | Waiting on gate 3 | `make gate-4` |
| 5 · Persistence | Pending | | | Waiting on gate 4 | `make gate-5` |
| 6 · Planner | Pending | | | Waiting on gate 5 | `make gate-6` |
| 7 · Evaluation | Pending | | | Waiting on gate 6 | `make gate-7` |
| 8 · Release | Pending | | | Waiting on gate 7 | `make gate-8 && make verify-all` |

Local workspace initialized with Git. The project brief stays beside this file and is excluded from commits. Raw evidence stays under `artifacts/`.

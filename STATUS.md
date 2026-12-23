# Rank 241 status

| Phase | Status | Evidence path | Last verified command | Known limitation | Next command |
|---|---|---|---|---|---|
| 0 · Project | Verified | [Evidence](docs/evidence/00.md) · [Learning](docs/learn/00.md) | `make gate-0` | Local Apple ASan runtime hangs before main. Linux CI configured. | `make gate-0` |
| 1 · Exact | Verified | [Evidence](docs/evidence/01.md) · [Learning](docs/learn/01.md) | `make gate-1`, `make capture-exact`, Linux sanitizer test | Ephemeral only. Slots for old versions accumulate. | `make gate-1` |
| 2 · Demo | Verified | [Evidence](docs/evidence/02.md) · [Learning](docs/learn/02.md) | `make gate-2`, loopback `make demo` smoke | Exact-grid playback only. Single browser timing sample. | `make gate-2` |
| 3 · HNSW | Verified | [Evidence](docs/evidence/03.md) · [Learning](docs/learn/03.md) | `make gate-3` | Fixed synthetic smoke only. Clang sanitizer used in Linux after GCC timeout. | `make gate-3` |
| 4 · Debugger | In progress | | | Filtered graph trace and regression gate pending | `make gate-4` once implemented |
| 5 · Persistence | Pending | | | Waiting on gate 4 | `make gate-5` |
| 6 · Planner | Pending | | | Waiting on gate 5 | `make gate-6` |
| 7 · Evaluation | Pending | | | Waiting on gate 6 | `make gate-7` |
| 8 · Release | Pending | | | Waiting on gate 7 | `make gate-8 && make verify-all` |

Local workspace initialized with Git. The project brief stays beside this file and is excluded from commits. Raw evidence stays under `artifacts/`.

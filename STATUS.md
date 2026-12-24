# Rank 241 status

| Phase | Status | Evidence path | Last verified command | Known limitation | Next command |
|---|---|---|---|---|---|
| 0 · Project | Verified | [Evidence](docs/evidence/00.md) · [Learning](docs/learn/00.md) | `make gate-0` | Local Apple ASan runtime hangs before main. Linux CI configured. | `make gate-0` |
| 1 · Exact | Verified | [Evidence](docs/evidence/01.md) · [Learning](docs/learn/01.md) | `make gate-1`, `make capture-exact`, Linux sanitizer test | Ephemeral only. Slots for old versions accumulate. | `make gate-1` |
| 2 · Demo | Verified | [Evidence](docs/evidence/02.md) · [Learning](docs/learn/02.md) | `make gate-2`, loopback `make demo` smoke | Exact-grid playback only. Single browser timing sample. | `make gate-2` |
| 3 · HNSW | Verified | [Evidence](docs/evidence/03.md) · [Learning](docs/learn/03.md) | `make gate-3` | Fixed synthetic smoke only. Clang sanitizer used in Linux after GCC timeout. | `make gate-3` |
| 4 · Debugger | Verified | [Evidence](docs/evidence/04.md) · [Learning](docs/learn/04.md) | `make gate-4` | Local in-memory snapshots. Truncated traversal evidence stays unknown. | `make gate-4` |
| 5 · Persistence | Verified | [Evidence](docs/evidence/05.md) · [Learning](docs/learn/05.md) | `make gate-5` | Process-death suite on APFS. Platform and power-loss scope in format guide. | `make gate-5` |
| 6 · Planner | Verified | [Evidence](docs/evidence/06.md) · [Learning](docs/learn/06.md) | `make gate-6` | The local-yield heuristic can choose a costlier fallback. | `make gate-6` |
| 7 · Evaluation | Verified | [Evidence](docs/evidence/07.md) · [Learning](docs/learn/07.md) | `make gate-7` | Adaptive and static chose identical work on the primary slices. Exact postings had lower p95. | `make gate-7` |
| 8 · Release | In progress | [Deployment](docs/deploy.md) · [Learning](docs/learn/08.md) | Phase 7 completed | Local subpath tests, recordings and clean checkout audit pending. | `make gate-8 && make verify-all` |

Local workspace initialized with Git. The project brief stays beside this file and is excluded from commits. Raw evidence stays under `artifacts/`.

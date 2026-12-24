# Cases to diagnose

| Case | Evidence to inspect | Local action |
|---|---|---|
| Exact B cutoff | At L=40 none of the ten targets is in the exact prefix. ID 4958 first enters at 241. | Run the [cutoff and repaired checks](../examples/README.md). |
| Smoke graph shortlist | At L=10 the exact prefix contains ID 2645 at rank nine, but the native graph shortlist lacks it. The base layer never scored it. | Open **How the graph searched**, then **Smoke graph miss**. [Evidence](evidence/04.md) |
| Full slots, missing targets | The smoke replay returns ten with recall 0.9. One exact target is absent. | Compare the exact-target and returned columns in the graph replay. |
| Adaptive extra work | On the synthetic retry tag, the first yield prompted a posting scan. Adaptive took 451 distance evaluations, while static reached full results with 382. | Trace the bounded retry fixture with `make gate-6`. [Work counters](evidence/06.md) |
| Held-out adaptive slowdown | For `scale-test-0957` at seed 613, adaptive was 1.075 ms slower in paired median timings. Both policies used seven attempts and 18,693 distance evaluations. | Repeat paired runs under the same conditions and inspect the pass variation. [Held-out report evidence](evidence/07.md) |
| Incomplete evidence | Two retained events are insufficient to determine per-target traversal states. | Review the truncated case from `make gate-4`. [Trace model](trace.md) |

The audit keeps user queries and vectors in local files. Match the corpus,
metric and sequence before interpreting external results. Missing external
candidate history leaves the actual traversal cause unknown.

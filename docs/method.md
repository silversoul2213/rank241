# Evaluation method

Run the native smoke, prepare both primary datasets, freeze validation and run
the held-out comparison in that order.

```sh
make setup-core
make setup-bench
make data-smoke
make bench-smoke
make data-scale
make data-tickets
make tune
make bench-final
make report
```

On the tested Apple arm64 host, setup used about 160 MB of benchmark wheels
and 95 MB of dataset and model downloads. Keep several GiB free for the
isolated environments, vectors and raw observations. Repeating the commands
uses verified local caches when the inputs and binaries agree. Run
`make gate-7` to regenerate summaries from the raw rows and verify the browser
replay. [Recorded results](evidence/07.md)

The Rank 241 and hnswlib runners both use native Release builds, preloaded rows, one CPU thread, 100 warmups per cell when available and three seeded shuffled passes. Timed statements include planning, search, filters and repeated graph work. Parsing, exact truth, index construction, serialization, embedding and rendering are outside the timer. [ANN-Benchmarks](https://github.com/erikbern/ann-benchmarks)

The independent NumPy oracle accumulates float64 terms in column order over stored float32 vectors, then ranks by distance and public ID. Its input hashes and saved answers are separate from the native search. Every exact plan and fallback is checked against those IDs and distances. Per-ID measurements use exact depth and membership rather than differences between aggregate recalls.

## Selection declared before held-out runs

The primary comparisons are the scale preset's clustered 10% tag and the broad synthetic intent groups on BANKING77. Validation sweeps unfiltered breadth 10–320 and filtered L 10, 40, 160 and 640. The exact-post work sweep focuses on the primary slices. Static and adaptive share each tested threshold of 64, 256 or 1,024 and starting L. The cap is 1,280.

Require recall at least 0.95 and fill 1 for both policies on both validation primary slices. Select the shared configuration with the lowest worst p95 ratio to exact_filtered. Tie-break by threshold and starting L. If no option qualifies, carry the default into test as a diagnostic finalist. The held-out label “promising” requires both to reach the quality bar, adaptive to lose at most 0.005 mean recall and adaptive p95 to fall by at least 10% across each of seeds 241, 613 and 997 on the named slice.

Held-out exact timings from seed 241 are shared across graph seeds. Per-cell latency percentiles use the nearest-rank definition and show n. A p99 is reported only with 1,000 or more observations in that cell and pass. Recall and fill are unavailable for empty truth. Report correct no-match requests and invalid IDs separately. Density slices use the exact eligible count within the global prefix of 40. Scale results also stratify by distance to centroid zero using the split median.

For the public ticket replay, select the lowest stable held-out query ID with underfill in the frozen fixed graph plan on the broad slice at seed 241. If all fill, select the first query. For a planner counterexample, rank paired primary queries by median adaptive-minus-static duration and keep the largest positive difference. This case illustrates a failure mode. Aggregate results use every declared query.

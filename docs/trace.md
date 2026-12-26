# Case and audit format

An explanation directory contains `case.json`, `events.jsonl`, `replay.json` and the full exact comparison. The case and event schemas live in [schemas](../schemas/). CMake embeds the schemas for the CLI. The browser imports them for lazy graph playback.

The dataset fingerprint covers metric, dimension, live public IDs in sorted order, stored float32 bits and tag bytes. The graph fingerprint covers the algorithm version, configuration, build order, levels and ordered edges. A case digest covers its canonical JSON object with keys sorted and the identity fields omitted. It includes the digest of the recorded event bytes. These fingerprints are local identity checks.

Each event has a consecutive sequence and a layer. A score event records the actual slot, ID and distance. The parent slot identifies the edge used to reach it when applicable. Eligibility in a display event is calculated after the graph decision. Replay describes an observed search. Missing events in a truncated trace leave target evidence unknown.

Replay checks enforce the saved exact and observed results and require the same graph for a strict native replay. Quality checks compare the new result with saved thresholds and report a graph fingerprint change. Export a new case directory for an intentional baseline change and review its differences before replacing an established case.

An external comparison requires a batch manifest with `dataset_fingerprint`, `metric` and `sequence` from the same snapshot. An omitted `returned_ids` runs the local plan. An empty array records an observed empty result. A returned list longer than the requested `k` is an input error. Include `candidate_ids` when an external shortlist was actually retained. Unverified external rows leave recall, fill and exact depth blank. The local replay command remains available for named fixtures and databases.

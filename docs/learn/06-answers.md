# 06 · Answers

1. It estimates the global prefix length needed for t eligible records using the observed yield with smoothing. It is a heuristic about locality.
2. Later attempts can score slots seen on earlier attempts. Distance work includes those repeats, while distinct work counts their union.
3. An approximate shortlist can include eligible records ranked below an exact filtered target. Fill has no information about which eligible records were returned.

With cap 120, the static plan can widen from 40 to 80 and fill the `retry` query. The adaptive estimate from the sparse first prefix can favor the posting scan sooner.

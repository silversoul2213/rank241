# Graph design

Rank 241 implements HNSW using the algorithm described by Malkov and Yashunin. The conventional construction and query parameters follow the hnswlib guide. [Paper](https://arxiv.org/abs/1603.09320), [Parameter guide](https://github.com/nmslib/hnswlib/blob/master/ALGO_PARAMS.md)

## Insertion

```text
sample this slot's highest layer from the seeded stream
if the graph is empty, install this slot as its entry
otherwise start from the previous entry
above the new tower, move to better neighbors until no move improves the key
for each layer shared by the old and new towers, highest to lowest:
    run the beam from the previous layer's result
    choose up to M candidates, nearest first with diversification
    install the outgoing edges from the new slot
    add the new slot to each chosen neighbor's outgoing list
    prune any overflowing list using the same selection rule
    pass the beam's retained slots down as entry points
if the new tower is taller, promote its slot to entry
```

Distance, public ID and slot give navigation keys a total order. Diversification rejects a candidate when a selected neighbor is strictly closer to the candidate than the insertion point is. Equal distances keep the candidate eligible for selection. Discarded neighbors fill spare capacity in distance order. A nearest-first option removes diversification for controlled comparison. Reverse-edge pruning can leave one-way edges. Diagnostic reachability follows directed base-layer edges.

The generator uses the standard `mt19937_64` stream with seed 241. Take the high 52 bits, add one half in double and scale by 2⁻⁵² to draw a number strictly inside (0, 1). Compute `floor(-log(U)/log(M))` and cap at 32. The build records the seed, algorithm version, insertion order and level assignments. Reproducibility is tested within one build.

## Search

```text
walk the upper layers greedily from the entry
at layer zero, enqueue the entry in a nearest-first frontier and a worst-first beam
while the frontier is nonempty:
    remove its nearest slot
    if the beam is full and that slot is worse than the beam's worst, stop
    for each unvisited outgoing neighbor:
        mark the neighbor and score it
        if a beam opening exists or this key improves the beam:
            enqueue it for exploration and retain it
            if the beam exceeds its bound, evict its worst
order the retained slots, drop stale versions, and keep up to L live slots
```

Degree caps are 2M on layer zero and M above it. Construction breadth sets the number of retained neighbors considered during insertion. Query breadth sets the retained navigation beam. The application chooses its pre-filter shortlist length L after removing dead rows. The visited and distinct-score buffers are reused across serial runs with an epoch reset when the counter wraps.

Keeping L fixed means a more accurate approximation can still converge to a global prefix that excludes every match. Old slots can take beam space until canonical rebuild. A full shortlist depends on actual graph discovery and live yield.

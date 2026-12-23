# 01 · Answers

1. The worst retained pair in ascending `(distance, ID)` order sits at the top. A better candidate can replace it in logarithmic time.
2. The live map must resolve to the new row. Posting scans must stop visiting the old slot and start visiting the new slot only for its current tags.
3. The nearest eligible row can be arbitrarily deep in global order. Geometry and the predicate together determine eligibility near the query.

The first tiny query emits ID 3 after two evaluations. The replacement removes ID 3 from `rare`, so the second query emits ID 9 after one.

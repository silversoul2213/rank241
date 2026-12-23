# 03 · Answers

1. The frontier expands the smallest candidate key. The beam needs direct access to its largest key for eviction and stopping.
2. M controls link density. Construction breadth controls the candidate pool used to build links. Query breadth controls the retained navigation candidates. L limits the live prefix inspected by post-filtering.
3. If eligible rows are deeper than L in the exact global order, returning that order's prefix still leaves them out.

With a beam of one, ID 40 is the only retained hit. ID 50 is scored from 30 and rejected. ID 20 is still enqueued from 10. The stop condition skips its edge to 50.

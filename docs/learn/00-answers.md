# 00 · Answers

1. It gives tied distances a deterministic total order. Insertion order cannot decide which tied row crosses the cutoff.
2. IDs range from 0 through 9,999, so ID differences cannot override a one-unit distance difference.
3. The grid oracle needs none. Integer arithmetic exactly represents the chosen fractional offsets after scaling by eight. The separate engine must compute squared distances for its float32 inputs.

Reversing inputs still puts 3 before 9 for the same score.

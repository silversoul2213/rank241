# Design decisions

## 00 · Keep the native build independent

The C++ engine, CLI and native tests configure directly with CMake. The project-local Python environment provisions the grid oracle and, where needed, a CMake executable. The engine has no vector library dependency. The Release and sanitizer builds both disable fast-math and contraction to keep the scalar accumulation contract testable.

The grid oracle encodes integer-scaled squared distance as the primary key and public ID as the secondary key. It counts records that precede each target. The native experiment will sort by the explicit pair.

## 01 · Assign a fresh slot on replacement

Vectors live in a contiguous float32 array. The live map resolves public IDs to slots. The metadata at an old slot keeps its identity when an upsert replaces the row. Exact scans visit only slots found in the live map or a posting, so replacement and erase remove old values immediately. A later graph can traverse old slots until a rebuild removes them.

Sorted posting vectors provide constant-time cardinality after map lookup. Insertions append a fresh slot. A removal finds the position by binary search and shifts the tail, counted separately from search work.

## 02 · Replay a native export in a static browser

The page draws the arithmetic grid and slices an exported ID order. Distances and exact targets come from the C++ program. Browser rendering time and native search work appear as separate measurements. The initial replay stays small, and a URL fragment selects only the public filter, cutoff and plan.

## 03 · Keep graph layers over stable slots

The graph indexes storage slots. A stale version stays reachable for navigation and can consume beam capacity. Live extraction precedes the shortlist cutoff. The canonical rebuild makes a compact row store in ascending public ID order and builds a new graph over those slots. It preserves exact live state and can change approximate results. [Graph design](hnsw.md)

## 04 · Attribute each target before aggregating

The debugger compares the exact eligible list, the exact global prefix, the graph shortlist and the returned hits from one snapshot. It uses base-layer events to explain what happened during traversal when the trace is complete. Case replay and quality expectations are explicit. [Trace format](trace.md)

## 05 · Publish the snapshot before rotating the log

A checkpoint installs its checksummed snapshot before replacing the WAL. The new log header names the snapshot sequence it requires. If a process dies between the two publications, the old log is still available and recovery verifies its frames while suppressing mutations the snapshot already covers. [Storage format](format.md)

## 06 · Count every retry

Static and adaptive share the same threshold and capped doubling schedule. Adaptive considers the first graph yield once. Both policies can fall back to exact posting search. The counters sum all work and count distinct scored slots as a union. [Planner evidence](evidence/06.md)

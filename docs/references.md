# Research and implementation references

- Malkov and Yashunin, *Efficient and robust approximate nearest neighbor search using Hierarchical Navigable Small World graphs*. Algorithms 1–4 guide native graph construction and traversal. [Paper](https://arxiv.org/abs/1603.09320)
- hnswlib parameter documentation provides baseline terminology for M, construction breadth and query breadth. [Parameter guide](https://github.com/nmslib/hnswlib/blob/master/ALGO_PARAMS.md)
- pgvector documents underfilled filtered ANN results and iterative scans. [Filtering](https://github.com/pgvector/pgvector#filtering)
- Patel et al., *ACORN: Performant and Predicate-Agnostic Search Over Vector Embeddings and Structured Data*, studies predicate-aware traversal. [Paper](https://arxiv.org/abs/2403.04871)
- PostgreSQL and SQLite document ordering requirements for recovery. [PostgreSQL WAL introduction](https://www.postgresql.org/docs/current/wal-intro.html), [SQLite atomic commit](https://sqlite.org/atomiccommit.html)
- ANN-Benchmarks separates the base collection from query sets and evaluates different quality and cost operating points. [Benchmark suite](https://github.com/erikbern/ann-benchmarks)
- Rank 241 grid coordinates, masks and independent integer-key method originated in Somil Agrawal's project brief. The runnable reproduction is [reference_grid.py](../tools/reference_grid.py).

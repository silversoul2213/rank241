# Workloads and attribution

The smoke and scale datasets use NumPy 2.2.6 with PCG64. Centroids, base, validation, test and mask permutations have separate streams. The scale preset uses 100,000 base vectors, 500 validation queries and 1,000 held-out queries at 128 dimensions. The dataset manifests record each input's digest. The reference oracle reads stored float32 vectors.

BANKING77 is by Iñigo Casanueva, Tadas Temcinas, Daniela Gerz, Matthew Henderson and Ivan Vulić, from *Efficient Intent Detection with Dual Sentence Encoders* (2020). The dataset uses CC BY 4.0. Rank 241 uses the official training rows as the index and partitions the official test rows within each intent by stable row position. The first ten per intent go to validation and the remaining thirty are held out. Synthetic partitions and broad intent groups are Rank 241 additions. The intent is supplied by the experiment. [Dataset card](https://huggingface.co/datasets/PolyAI/banking77), [paper](https://arxiv.org/abs/2003.04807), [license](https://creativecommons.org/licenses/by/4.0/)

The encoder is Sentence Transformers' all-MiniLM-L6-v2 under Apache 2.0. It runs on the local CPU in evaluation mode in batches of 32, writing normalized 384-dimensional float32 vectors. The public replay uses anonymized numeric row IDs. [Model card](https://huggingface.co/sentence-transformers/all-MiniLM-L6-v2)

The two upstream revisions, file sizes and digests are in [sources.json](../bench/sources.json). Setup verifies the safetensors weights and dataset files before using their caches. The original text and model weights stay out of the static bundle.

hnswlib 0.8.0 is an isolated native benchmark dependency under Apache 2.0. Its archive digest is locked in the download tool. Rank 241's engine and ordinary CLI link only the project implementation. [hnswlib release](https://github.com/nmslib/hnswlib/releases/tag/v0.8.0)

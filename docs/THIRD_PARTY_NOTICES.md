# Third-party notices

## Browser and native code

The local static package includes full notice texts for these npm runtime
dependencies. Versions come from [package-lock.json](../web/package-lock.json).

| Dependency | Version | License |
|---|---|---|
| Ajv | 8.17.1 | MIT |
| fast-deep-equal | 3.1.3 | MIT |
| fast-uri | 3.1.9 | BSD-3-Clause |
| json-schema-traverse | 1.0.0 | MIT |
| require-from-string | 2.0.2 | MIT |

The native JSON parser is nlohmann/json 3.12.0. Its [MIT notice](../third_party/nlohmann/LICENSE.MIT)
ships with its [vendored header](../third_party/nlohmann/json.hpp). The isolated
benchmark builds hnswlib 0.8.0 under Apache 2.0 from a verified archive.
[Native dependencies](../third_party/README.md)

## Workload attribution

BANKING77 is by Iñigo Casanueva, Tadas Temcinas, Daniela Gerz, Matthew Henderson
and Ivan Vulić, *Efficient Intent Detection with Dual Sentence Encoders* (2020).
Rank 241 adds a deterministic split, embeddings and synthetic grouped tags. The
public replay uses row IDs and the experiment's supplied intent. It contains no
original ticket passages or data files. [Dataset](https://huggingface.co/datasets/PolyAI/banking77)
· [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)

The all-MiniLM-L6-v2 encoder is from Sentence Transformers under Apache 2.0.
The optional experiment fetches its pinned weights to a local cache.
[Model](https://huggingface.co/sentence-transformers/all-MiniLM-L6-v2)
· [Dataset and model revisions](../bench/sources.json)

The proposed license for owner review covers project-authored material only.
[MIT proposal](LICENSE.proposed.txt) · [SPDX MIT text](https://spdx.org/licenses/MIT.html)

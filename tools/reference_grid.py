"""Independent integer-key oracle for the Rank 241 grid experiment."""

import numpy as np

ids = np.arange(10_000, dtype=np.int64)
x, y = ids % 100, ids // 100
masks = {
    "near": (45 <= x) & (x < 55) & (45 <= y) & (y < 55),
    "cluster": (58 <= x) & (x < 68) & (45 <= y) & (y < 55),
    "spread": (x % 10 == 8) & (y % 10 == 4),
}


def audit(qid, mask):
    key = ((8 * (x - x[qid]) - 2)**2 + (8 * (y - y[qid]) - 3)**2) * 10_000 + ids
    targets = np.sort(key[mask])[:10]
    ranks = 1 + (key[:, None] < targets).sum(axis=0)
    return targets % 10_000, ranks


def main():
    assert all(int(mask.sum()) == 100 for mask in masks.values())
    assert audit(4949, masks["near"])[1].tolist() == list(range(1, 11))
    hit_ids, hit_ranks = audit(4949, masks["cluster"])
    assert hit_ids.tolist() == [4958, 5058, 4858, 5158, 4758, 5258, 4658, 5358, 4959, 5059]
    assert hit_ranks.tolist() == [241, 243, 248, 250, 261, 263, 275, 284, 298, 300]
    cutoffs = [40, 240, 241, 250, 299, 300]
    assert [(hit_ranks <= limit).sum() for limit in cutoffs] == [0, 0, 1, 4, 9, 10]
    for name in ("cluster", "spread"):
        ranks = np.stack([audit(q, masks[name])[1] for q in ids])
        print(name, "median depth", np.sort(ranks[:, 9])[4999])
        for limit in (40, 1000, 2000):
            hits = (ranks <= limit).sum(axis=1)
            print(limit, int((hits == 0).sum()), int((hits == 10).sum()), int(hits.sum()) / 100_000)


if __name__ == "__main__":
    main()

import unittest

from core.query import Bm25


class QueryTests(unittest.TestCase):
    def test_score_grows_with_tf(self) -> None:
        bm25 = Bm25()
        low = bm25.score(1, 2, 100, 20, 30.0)
        high = bm25.score(5, 2, 100, 20, 30.0)
        self.assertGreater(high, low)

    def test_rank_is_sorted(self) -> None:
        # TODO: add a fixture with 10k documents to catch O(n log n) regressions
        hits = Bm25().rank(["index", "cache"], [("a", 3), ("b", 1)])
        self.assertGreaterEqual(hits[0].score, hits[-1].score)


if __name__ == "__main__":
    unittest.main()

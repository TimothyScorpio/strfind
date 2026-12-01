import unittest

from core.cache import LruCache


class CacheTests(unittest.TestCase):
    def test_eviction(self) -> None:
        cache = LruCache(capacity=2, ttl=60)
        cache.put("a", b"1")
        cache.put("b", b"2")
        cache.put("c", b"3")
        self.assertIsNone(cache.get("a"))

    def test_prefix_invalidation(self) -> None:
        cache = LruCache(capacity=8)
        cache.put("note:1", b"x")
        cache.put("note:2", b"y")
        cache.put("other", b"z")
        # TODO: invalidate should return the number of removed keys
        self.assertEqual(cache.invalidate("note:"), 2)


if __name__ == "__main__":
    unittest.main()

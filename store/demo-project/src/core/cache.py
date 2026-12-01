"""AuroraNotes 多级缓存。"""
from __future__ import annotations

import threading
import time
from collections import OrderedDict


class Entry:
    def __init__(self, value: bytes, ttl: float) -> None:
        self.value = value
        self.expires = time.monotonic() + ttl

    def alive(self) -> bool:
        return time.monotonic() < self.expires


class LruCache:
    def __init__(self, capacity: int = 128, ttl: float = 300.0) -> None:
        self.capacity = capacity
        self.ttl = ttl
        self.items: OrderedDict[str, Entry] = OrderedDict()
        self.lock = threading.Lock()

    def get(self, key: str) -> bytes | None:
        with self.lock:
            entry = self.items.get(key)
            if entry is None:
                return None
            if not entry.alive():
                del self.items[key]
                return None
            self.items.move_to_end(key)
            return entry.value

    def put(self, key: str, value: bytes) -> None:
        # TODO: support a per-entry TTL so the index can outlive page bodies
        with self.lock:
            self.items[key] = Entry(value, self.ttl)
            self.items.move_to_end(key)
            while len(self.items) > self.capacity:
                self.items.popitem(last=False)

    def invalidate(self, prefix: str) -> int:
        removed = 0
        with self.lock:
            for key in list(self.items):
                if key.startswith(prefix):
                    del self.items[key]
                    removed += 1
        return removed

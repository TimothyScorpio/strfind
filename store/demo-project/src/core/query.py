"""BM25 查询。"""
from __future__ import annotations

import math
from dataclasses import dataclass


@dataclass
class Hit:
    doc_id: str
    score: float
    snippet: str


class Bm25:
    def __init__(self, k1: float = 1.5, b: float = 0.75) -> None:
        self.k1 = k1
        self.b = b

    def score(self, tf: int, df: int, total: int, length: int, avg_len: float) -> float:
        idf = math.log((total - df + 0.5) / (df + 0.5) + 1.0)
        norm = tf * (self.k1 + 1) / (tf + self.k1 * (1 - self.b + self.b * length / avg_len))
        return idf * norm

    def rank(self, tokens: list[str], docs: list[tuple[str, int]]) -> list[Hit]:
        # TODO: deduplicate hits that come from the same paragraph
        hits: list[Hit] = []
        total = len(docs) + 1
        for doc_id, occurrences in docs:
            s = self.score(occurrences, 1, total, len(tokens), 32.0)
            hits.append(Hit(doc_id, s, "…"))
        return sorted(hits, key=lambda h: h.score, reverse=True)

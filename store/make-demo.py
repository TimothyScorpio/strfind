#!/usr/bin/env python
"""Create the sample project used by Store screenshots (store/demo-project).

The files are small, realistic-looking sources with TODO markers at known
line numbers.  They are only demo data for screenshots; the app does not ship
them.
"""

from __future__ import annotations

from pathlib import Path
from textwrap import dedent

ROOT = Path(__file__).resolve().parent / "demo-project"

FILES: dict[str, str] = {
    "src/core/cache.py": """\
\"\"\"AuroraNotes 多级缓存。\"\"\"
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
""",
    "src/core/indexer.py": """\
\"\"\"增量索引器。\"\"\"
from __future__ import annotations

import hashlib
import os
from dataclasses import dataclass
from pathlib import Path


@dataclass
class Document:
    path: Path
    fingerprint: str
    tokens: list[str]


def fingerprint(path: Path) -> str:
    digest = hashlib.blake2b(digest_size=16)
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(65536), b""):
            digest.update(chunk)
    return digest.hexdigest()


class Indexer:
    def __init__(self, root: Path) -> None:
        self.root = root
        self.seen: dict[str, str] = {}

    def walk(self) -> list[Path]:
        # TODO: skip directories such as .git and node_modules without a full read
        files: list[Path] = []
        for dirpath, dirnames, filenames in os.walk(self.root):
            dirnames[:] = [d for d in dirnames if not d.startswith(".")]
            files.extend(Path(dirpath) / name for name in filenames)
        return files

    def update(self) -> int:
        changed = 0
        for path in self.walk():
            try:
                mark = fingerprint(path)
            except OSError:
                continue
            if self.seen.get(str(path)) == mark:
                continue
            # TODO: move tokenization to a worker pool for large vaults
            self.seen[str(path)] = mark
            changed += 1
        return changed


def tokenize(text: str) -> list[str]:
    latin = text.lower().split()
    chinese = [text[i : i + 2] for i in range(len(text) - 1) if "\\u4e00" <= text[i] <= "\\u9fff"]
    return latin + chinese
""",
    "src/core/query.py": """\
\"\"\"BM25 查询。\"\"\"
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
""",
    "src/core/storage.py": """\
\"\"\"本地存储与迁移。\"\"\"
from __future__ import annotations

import sqlite3
from pathlib import Path

SCHEMA = '''
CREATE TABLE IF NOT EXISTS documents (
    id TEXT PRIMARY KEY,
    path TEXT NOT NULL,
    fingerprint TEXT NOT NULL
);
'''


class DocumentStore:
    def __init__(self, db_path: Path) -> None:
        self.conn = sqlite3.connect(db_path)
        self.conn.execute(SCHEMA)

    def upsert(self, doc_id: str, path: str, fingerprint: str) -> None:
        self.conn.execute(
            "INSERT OR REPLACE INTO documents (id, path, fingerprint) VALUES (?, ?, ?)",
            (doc_id, path, fingerprint),
        )

    def close(self) -> None:
        self.conn.commit()
        self.conn.close()

    def vacuum(self) -> None:
        # TODO: run VACUUM on a background thread; it blocks the UI today
        self.conn.execute("VACUUM")
""",
    "src/web/app.js": """\
// AuroraNotes 搜索面板。
const input = document.querySelector("#query");
const results = document.querySelector("#results");

const state = {
  query: "",
  items: [],
  loading: false,
};

function render() {
  results.replaceChildren();
  for (const item of state.items) {
    const row = document.createElement("li");
    const title = document.createElement("strong");
    title.textContent = item.title;
    const snippet = document.createElement("p");
    snippet.textContent = item.snippet;
    row.append(title, snippet);
    results.append(row);
  }
  results.dataset.loading = String(state.loading);
}

async function search(query) {
  state.loading = true;
  render();
  // TODO: cancel stale requests with AbortController when the user keeps typing
  const response = await fetch(`/api/search?q=${encodeURIComponent(query)}`);
  const payload = await response.json();
  state.items = payload.items;
  state.loading = false;
  render();
}

input.addEventListener("input", (event) => {
  state.query = event.target.value.trim();
  if (state.query.length >= 2) search(state.query);
});

// TODO: remember the last query in localStorage
""",
    "src/web/search.js": """\
// 搜索页的路由与快捷键。
import { search } from "./app.js";

const form = document.querySelector("#search-form");
const input = document.querySelector("#query");

form.addEventListener("submit", (event) => {
  event.preventDefault();
  search(input.value.trim());
});

window.addEventListener("keydown", (event) => {
  if (event.key === "/" && document.activeElement !== input) {
    // TODO: focus the search box even when a modal is open
    event.preventDefault();
    input.focus();
  }
});

// TODO: show "no results" instead of an empty list
""",
    "docs/architecture.md": """\
# 架构说明

AuroraNotes 由采集器、索引器与查询层组成，所有数据保存在本机。

## 采集器

扫描笔记目录，记录修改时间与内容指纹，支持增量更新。

TODO: 增加 WebDAV 采集器，并在断线时保留最后一份快照。

## 索引器

把正文切成 token，写入倒排索引。中文使用双字哈希，英文按空白切分。

- 写入是批量的，每 10 万条提交一次
- 崩溃后从最后一个提交点恢复

## 查询层

接收关键词，按 BM25 排序返回前 50 条，并附带命中片段。

## 缓存

热点查询走内存 LRU，冷查询回落到磁盘。缓存键包含归一化后的查询串。

## 监控

TODO: 暴露 /metrics 端点，记录查询延迟与命中率。

## 已知问题

1. 超长文档（> 2 MB）会被跳过，需要分块。
2. 中文繁体与简体的 token 没有合并。
""",
    "docs/search.md": """\
# 搜索设计

## 分词

英文按空白与标点切分；中文使用双字（bigram）索引。

## 排序

BM25 + 标题权重。标题命中权重乘以 1.8。

## 高亮

返回片段时保留原文，前端只做区间高亮，避免 HTML 注入。

## 待办

TODO: 为拼音搜索建立别名表

TODO: 让用户选择“只搜标题”或“只搜正文”
""",
    "docs/roadmap.md": """\
# 路线图

## 已完成

- 本地索引
- 中文二分词
- 增量更新

## 进行中

- 导出为 HTML
- 搜索结果排序

## 计划

TODO: 同步冲突的可视化合并界面

TODO: 移动端只读视图

TODO: 插件系统（需要新的权限模型）
""",
    "tests/test_cache.py": """\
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
""",
    "tests/test_query.py": """\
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
""",
    "scripts/bench.py": """\
\"\"\"索引吞吐基准。\"\"\"
from __future__ import annotations

import argparse
import time
from pathlib import Path


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("root", type=Path)
    parser.add_argument("--rounds", type=int, default=3)
    args = parser.parse_args()

    # TODO: print p50/p95 instead of only the mean
    for round_no in range(args.rounds):
        started = time.perf_counter()
        total = sum(1 for _ in args.root.rglob("*") if _.is_file())
        elapsed = time.perf_counter() - started
        print(f"round {round_no}: {total} files in {elapsed:.3f}s")


if __name__ == "__main__":
    main()
""",
    "config/default.json": """\
{
  "index": {
    "root": "~/AuroraNotes",
    "exclude": [".git", "node_modules", ".obsidian"],
    "batch_size": 100000
  },
  "cache": {
    "capacity": 128,
    "ttl_seconds": 300
  },
  "ui": {
    "theme": "system",
    "page_size": 50
  }
}
""",
    "README.md": """\
# AuroraNotes

本地优先的笔记与全文搜索示例项目。所有内容只存在本机，不要求登录。

## 功能

- Markdown 编辑与实时预览
- 全文搜索，支持中文分词
- 增量索引与崩溃恢复
- 导出为 HTML / PDF

## 开发

```bash
npm install
npm run dev
```

## 待办

TODO: 为同步冲突设计一个可视化的合并界面

TODO: 增加“仅搜索当前文件夹”的开关

## 许可

示例项目，仅用于展示 StrFind 的搜索结果。
""",
}


def main() -> None:
    for name, content in FILES.items():
        path = ROOT / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(dedent(content), encoding="utf-8")
    print(f"wrote {len(FILES)} demo files to {ROOT.relative_to(Path.cwd())}")


if __name__ == "__main__":
    main()

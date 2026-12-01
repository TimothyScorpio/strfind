"""增量索引器。"""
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
    chinese = [text[i : i + 2] for i in range(len(text) - 1) if "\u4e00" <= text[i] <= "\u9fff"]
    return latin + chinese

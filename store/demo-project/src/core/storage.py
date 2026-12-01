"""本地存储与迁移。"""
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

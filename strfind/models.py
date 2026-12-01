"""数据模型：搜索选项与结果结构（不依赖 tkinter，可被 CLI / 测试直接复用）。"""

from __future__ import annotations

import re
from dataclasses import dataclass, field, replace
from typing import Any, Iterable, Optional

__all__ = [
    "DEFAULT_EXCLUDE_DIRS",
    "SearchOptions",
    "LineHit",
    "FileHit",
    "SearchStats",
    "SearchError",
    "parse_glob_list",
]

#: 默认跳过的目录名（大小写不敏感比较）
DEFAULT_EXCLUDE_DIRS: tuple[str, ...] = (
    ".git",
    ".hg",
    ".svn",
    "node_modules",
    "__pycache__",
    ".mypy_cache",
    ".pytest_cache",
    ".ruff_cache",
    ".venv",
    "venv",
    "env",
    "build",
    "dist",
    ".tox",
    ".idea",
    ".vs",
    ".vscode",
    ".gradle",
    ".next",
    ".nuxt",
    "target",
    ".cache",
    "site-packages",
    "$recycle.bin",
    "system volume information",
    "appdata",
)

#: 行摘要最大长度
EXCERPT_WIDTH = 240

#: 单个文件最多保存多少个逐行命中（计数不受影响），防止一个文件耗尽内存
MAX_HITS_PER_FILE = 5000


class SearchError(Exception):
    """用户可修正的搜索错误（如正则表达式非法、目录不存在）。"""


def parse_glob_list(text: str | Iterable[str] | None) -> tuple[str, ...]:
    """把用户输入的过滤器解析成 glob 元组。

    支持 `*.py,*.md` / `*.py *.md` / `*.py;*.md` 以及列表输入。
    只写了扩展名（无通配符且无点号）时自动补成 `*.ext`，例如 ``py`` -> ``*.py``。
    """
    if text is None:
        return ()
    if isinstance(text, str):
        tokens = re.split(r"[,;\s]+", text.strip())
    else:
        tokens = [str(t) for t in text]
    out: list[str] = []
    for tok in tokens:
        tok = tok.strip().strip(",").strip(";")
        if not tok:
            continue
        if "*" not in tok and "?" not in tok and "." not in tok:
            tok = "*." + tok
        if tok not in out:
            out.append(tok)
    return tuple(out)


@dataclass(frozen=True)
class SearchOptions:
    """一次搜索的全部选项（不可变，便于在 worker 线程间安全共享）。"""

    root: str
    query: str

    # --- 匹配语义 (R2) ---
    case_sensitive: bool = False
    whole_word: bool = False
    use_regex: bool = False

    # --- 上下文预览 (R3) ---
    context_before: int = 10
    context_after: int = 10

    # --- 过滤 ---
    include_globs: tuple[str, ...] = ()
    exclude_globs: tuple[str, ...] = ()
    exclude_dirs: tuple[str, ...] = DEFAULT_EXCLUDE_DIRS
    recursive: bool = True
    skip_binary: bool = True
    max_file_mb: float = 10.0
    encoding: Optional[str] = None  # None = 自动探测

    # --- 资源上限 ---
    max_files: int = 0  # 0 = 不限
    workers: int = 0  # 0 = 自动

    def with_overrides(self, **kwargs: Any) -> "SearchOptions":
        return replace(self, **kwargs)

    def describe(self) -> str:
        """人类可读的模式摘要，用于窗口标题与状态栏。"""
        bits = []
        bits.append("正则" if self.use_regex else "字面量")
        bits.append("区分大小写" if self.case_sensitive else "忽略大小写")
        if self.whole_word:
            bits.append("全词")
        return " / ".join(bits)


@dataclass(frozen=True)
class LineHit:
    """单行命中信息。

    ``spans`` 是**原始行**的字符区间（半开区间，1-based 行号配合使用）；
    预览面板会用自己的窗口文本重新匹配，因此行摘要截断不影响高亮。
    """

    line_no: int
    count: int
    spans: tuple[tuple[int, int], ...] = ()
    excerpt: str = ""


@dataclass(frozen=True)
class FileHit:
    """单个文件的命中汇总（R4）。"""

    path: str
    encoding: str
    occurrences: int
    hits: tuple[LineHit, ...] = ()
    #: 命中行总数（``hits`` 可能被 ``MAX_HITS_PER_FILE`` 截断时用此字段保证计数准确）
    total_hit_lines: int = 0
    #: ``hits`` 是否因为超过上限而被截断（计数仍然完整）
    truncated_hits: bool = False

    @property
    def hit_lines(self) -> int:
        """命中行数（与"出现次数"区分：同一行出现 3 次算 1 行 3 次）。"""
        return self.total_hit_lines or len(self.hits)

    def line_hit(self, line_no: int) -> Optional[LineHit]:
        for h in self.hits:
            if h.line_no == line_no:
                return h
        return None

    def as_dict(self, *, with_excerpt: bool = True) -> dict[str, Any]:
        return {
            "path": self.path,
            "encoding": self.encoding,
            "occurrences": self.occurrences,
            "hit_lines": self.hit_lines,
            "truncated_hits": self.truncated_hits,
            "hits": [
                {
                    "line": h.line_no,
                    "count": h.count,
                    "spans": [list(s) for s in h.spans],
                    **({"text": h.excerpt} if with_excerpt else {}),
                }
                for h in self.hits
            ],
        }


@dataclass
class SearchStats:
    """扫描过程与结果统计。"""

    files_scanned: int = 0
    files_matched: int = 0
    occurrences: int = 0
    matched_lines: int = 0
    bytes_read: int = 0
    elapsed_s: float = 0.0
    errors: list[tuple[str, str]] = field(default_factory=list)
    skipped: int = 0
    dirs_pruned: int = 0
    cancelled: bool = False
    limit_reached: bool = False

    def add_error(self, path: str, message: str, limit: int = 50) -> None:
        if len(self.errors) < limit:
            self.errors.append((path, message))

    def as_dict(self) -> dict[str, Any]:
        return {
            "files_scanned": self.files_scanned,
            "files_matched": self.files_matched,
            "occurrences": self.occurrences,
            "matched_lines": self.matched_lines,
            "bytes_read": self.bytes_read,
            "elapsed_s": round(self.elapsed_s, 3),
            "skipped": self.skipped,
            "errors": [{"path": p, "error": m} for p, m in self.errors],
            "cancelled": self.cancelled,
            "limit_reached": self.limit_reached,
        }


def make_excerpt(line: str, spans: tuple[tuple[int, int], ...], width: int = EXCERPT_WIDTH) -> str:
    """生成就近包含首个匹配点的行摘要，避免超长行把 UI 撑爆。"""
    if len(line) <= width:
        return line.strip()
    start = spans[0][0] if spans else 0
    left = max(0, start - width // 3)
    right = min(len(line), left + width)
    left = max(0, right - width)
    prefix = "…" if left > 0 else ""
    suffix = "…" if right < len(line) else ""
    return prefix + line[left:right].strip() + suffix

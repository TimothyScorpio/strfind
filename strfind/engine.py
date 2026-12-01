"""搜索引擎：目录遍历 → 并行单文件匹配 → 流式结果（GUI 与 CLI 共用）。

本模块**不导入 tkinter**，可单线程同步调用（CLI/测试），也可由 GUI 放到后台线程里跑。

用法::

    engine = SearchEngine(SearchOptions(root=".", query="TODO"))
    stats = engine.search(on_file=lambda hit: ..., on_progress=lambda s: ..., cancel=evt)
"""

from __future__ import annotations

import concurrent.futures as cf
import fnmatch
import os
import re
import sys
import threading
import time
from typing import Callable, Iterator, NamedTuple, Optional, Pattern

from .models import (
    FileHit,
    LineHit,
    MAX_HITS_PER_FILE,
    SearchError,
    SearchOptions,
    SearchStats,
    make_excerpt,
    parse_glob_list,
)
from .textutil import sniff_is_binary, decode_bytes, split_lines

__all__ = ["SearchEngine", "compile_query", "iter_files", "search_file", "TaskResult"]


def compile_query(opts: SearchOptions) -> Pattern[str]:
    r"""按选项编译匹配正则 (R2)。

    全词用 ``(?<!\w)(?:…)(?!\\w)`` 而不是 ``\b``：``\b`` 对 ``-foo-``、
    中英混排等边界的判定不符合直觉。
    """
    query = opts.query
    if not query:
        raise SearchError("请输入要搜索的内容")
    if opts.use_regex:
        body = query
    else:
        body = re.escape(query)
    if opts.whole_word:
        body = r"(?<!\w)(?:" + body + r")(?!\w)"
    flags = 0 if opts.case_sensitive else re.IGNORECASE
    if not opts.case_sensitive and re.search(r"[^\x00-\x7f]", query):
        flags |= re.UNICODE  # 显式声明，避免依赖默认值
    try:
        return re.compile(body, flags)
    except re.error as exc:  # 交给上层显示，不崩进程
        raise SearchError(f"正则表达式错误：{exc}") from exc


class TaskResult(NamedTuple):
    """单个文件的处理结果（worker → 主线程聚合，因此无需加锁）。"""

    path: str
    hit: Optional[FileHit]
    note: Optional[str]  # None / "binary" / "too-large" / "empty" / 错误信息
    bytes_read: int


def _match_globs(name: str, globs: tuple[str, ...]) -> bool:
    for g in globs:
        if fnmatch.fnmatch(name, g):
            return True
    return False


def iter_files(
    root: str,
    opts: SearchOptions,
    should_cancel: Optional[Callable[[], bool]] = None,
    on_error: Optional[Callable[[str, str], None]] = None,
) -> Iterator[tuple[str, int]]:
    """遍历目录产出 ``(文件路径, 字节数)``，负责目录裁剪与文件过滤。"""
    if not os.path.isdir(root):
        raise SearchError(f"目录不存在：{root}")

    excl_dirs = {d.lower() for d in opts.exclude_dirs if d}
    max_bytes = int(opts.max_file_mb * 1024 * 1024)
    root_abs = os.path.abspath(root)

    def walk_error(exc: OSError) -> None:
        if on_error:
            path = getattr(exc, "filename", None) or str(exc)
            on_error(path, str(exc.strerror or exc))

    for dirpath, dirnames, filenames in os.walk(
        root, topdown=True, onerror=walk_error, followlinks=False
    ):
        if should_cancel and should_cancel():
            return
        # 裁剪噪声目录（大小写不敏感）；不递归时只保留根目录一层
        dirnames[:] = [
            d for d in dirnames if d.lower() not in excl_dirs and not d.startswith("$")
        ]
        if not opts.recursive and os.path.abspath(dirpath) == root_abs:
            dirnames[:] = []
        for name in filenames:
            if should_cancel and should_cancel():
                return
            if opts.exclude_globs and _match_globs(name, opts.exclude_globs):
                continue
            if opts.include_globs and not _match_globs(name, opts.include_globs):
                continue
            path = os.path.join(dirpath, name)
            try:
                st = os.stat(path)
            except OSError as exc:
                if on_error:
                    on_error(path, str(exc.strerror or exc))
                continue
            if not st.st_size:
                yield path, 0
                continue
            if st.st_size > max_bytes:
                yield path, st.st_size  # search_file 会标记 too-large
                continue
            yield path, st.st_size


def search_file(path: str, size: int, pattern: Pattern[str], opts: SearchOptions) -> TaskResult:
    """在单个文件中查找所有出现位置（R4：同时统计出现次数与命中行数）。"""
    max_bytes = int(opts.max_file_mb * 1024 * 1024)
    if size == 0:
        return TaskResult(path, None, "empty", 0)
    if size > max_bytes:
        return TaskResult(path, None, "too-large", 0)
    try:
        with open(path, "rb") as fh:
            data = fh.read(max_bytes + 1)
    except OSError as exc:
        return TaskResult(path, None, str(exc.strerror or exc), 0)

    if opts.skip_binary and sniff_is_binary(data[:4096]):
        return TaskResult(path, None, "binary", len(data))

    try:
        text, enc = decode_bytes(data, opts.encoding)
    except Exception as exc:  # 兜底：任何解码问题都不应终止整次搜索
        return TaskResult(path, None, f"解码失败：{exc}", len(data))

    lines = split_lines(text)
    hits: list[LineHit] = []
    occurrences = 0
    total_hit_lines = 0
    truncated = False
    for idx, line in enumerate(lines, 1):
        if not line:
            continue
        try:
            spans = tuple((m.start(), m.end()) for m in pattern.finditer(line))
        except Exception:
            spans = ()
        if not spans:
            continue
        occurrences += len(spans)
        total_hit_lines += 1
        if len(hits) < MAX_HITS_PER_FILE:
            hits.append(LineHit(line_no=idx, count=len(spans), spans=spans, excerpt=make_excerpt(line, spans)))
        else:
            truncated = True

    if not hits:
        return TaskResult(path, None, None, len(data))
    hit = FileHit(
        path=path,
        encoding=enc,
        occurrences=occurrences,
        hits=tuple(hits),
        total_hit_lines=total_hit_lines,
        truncated_hits=truncated,
    )
    return TaskResult(path, hit, None, len(data))


class SearchEngine:
    """在后台线程中运行的搜索控制器（R1–R4 的执行者）。"""

    def __init__(self, options: SearchOptions) -> None:
        self.options = options
        self.pattern = compile_query(options)
        self.stats = SearchStats()

    # ------------------------------------------------------------------ #
    @property
    def workers(self) -> int:
        n = self.options.workers
        if n and n > 0:
            return min(int(n), 32)
        return max(2, min(8, (os.cpu_count() or 2) * 2))

    def search(
        self,
        *,
        on_file: Optional[Callable[[FileHit], None]] = None,
        on_progress: Optional[Callable[[SearchStats], None]] = None,
        cancel: Optional[threading.Event] = None,
        progress_interval: float = 0.2,
    ) -> SearchStats:
        """执行一次完整搜索。阻塞直到完成/取消，返回统计信息。

        ``on_file`` / ``on_progress`` 在本线程回调，异常会被吞掉以免中断扫描。
        """
        opts = self.options
        stats = self.stats
        stats.errors = []
        t0 = time.perf_counter()
        last_tick = 0.0
        max_inflight = self.workers * 4
        limit = int(opts.max_files) if opts.max_files and opts.max_files > 0 else 0

        def cancelled() -> bool:
            return bool(cancel and cancel.is_set())

        def note_error(path: str, message: str) -> None:
            stats.add_error(path, message)

        def emit_progress(force: bool = False) -> None:
            nonlocal last_tick
            now = time.perf_counter()
            if not on_progress or (not force and now - last_tick < progress_interval):
                return
            last_tick = now
            stats.elapsed_s = now - t0
            try:
                on_progress(self._snapshot(stats))
            except Exception:
                pass

        with cf.ThreadPoolExecutor(max_workers=self.workers, thread_name_prefix="strfind") as pool:
            pending: set[cf.Future] = set()
            try:
                for path, size in iter_files(opts.root, opts, cancelled, note_error):
                    pending.add(pool.submit(search_file, path, size, self.pattern, opts))
                    if len(pending) >= max_inflight:
                        done, pending = cf.wait(pending, return_when=cf.FIRST_COMPLETED)
                        for fut in done:
                            self._absorb(fut, stats, on_file)
                    emit_progress()
                    if limit and stats.files_matched >= limit:
                        stats.limit_reached = True
                        break
                for fut in cf.as_completed(list(pending)):
                    self._absorb(fut, stats, on_file)
                    if limit and stats.files_matched >= limit:
                        stats.limit_reached = True
                        break
            finally:
                for fut in pending:
                    fut.cancel()

        stats.cancelled = cancelled()
        stats.elapsed_s = time.perf_counter() - t0
        emit_progress(force=True)
        return stats

    # ------------------------------------------------------------------ #
    def _absorb(self, fut: cf.Future, stats: SearchStats, on_file: Optional[Callable[[FileHit], None]]) -> None:
        try:
            res: TaskResult = fut.result()
        except Exception as exc:  # worker 内部已尽量兜底
            stats.add_error("", f"内部错误：{exc!r}")
            return
        stats.files_scanned += 1
        stats.bytes_read += res.bytes_read
        if res.note:
            if res.note in ("binary", "empty", "too-large"):
                stats.skipped += 1
            else:
                stats.add_error(res.path, res.note)
            return
        if res.hit is None:
            return
        hit = res.hit
        stats.files_matched += 1
        stats.occurrences += hit.occurrences
        stats.matched_lines += hit.hit_lines
        if on_file:
            try:
                on_file(hit)
            except Exception:
                pass

    @staticmethod
    def _snapshot(stats: SearchStats) -> SearchStats:
        snap = SearchStats(**{k: v for k, v in stats.__dict__.items() if k != "errors"})
        snap.errors = list(stats.errors)
        return snap

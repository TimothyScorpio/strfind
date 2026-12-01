"""文本层：二进制探测、编码识别、按行号取上下文窗口（R3 的底层能力）。

设计要点
--------
* 行号一律 **1-based**，与编辑器一致；换行统一为 ``\n``，且不按 Unicode 行分隔符
  （``\x0b``/``\x0c``/``\u2028`` …）拆行，保证行号与主流编辑器一致。
* 编码识别顺序：BOM → UTF-8 严格 → GB18030 严格（覆盖 GBK/GB2312）→ cp1252 → UTF-8 replace 兜底。
* 预览采用"按需取窗口"，配合 :class:`TextCache` 的 LRU，避免把整目录文本常驻内存。
"""

from __future__ import annotations

import codecs
import os
from collections import OrderedDict
from dataclasses import dataclass, field
from typing import Optional

__all__ = [
    "MAX_LINE_DISPLAY",
    "_utf16ish",
    "sniff_is_binary",
    "decode_bytes",
    "split_lines",
    "read_lines",
    "Window",
    "read_window",
    "TextCache",
]

#: 预览时单行最大显示长度（超出截断，避免一行几 MB 拖垮 UI）
MAX_LINE_DISPLAY = 2000

#: 判定二进制时探测的字节数
_SNIFF_SIZE = 4096

# BOM 顺序很重要：UTF-32-LE 的 BOM 以 UTF-16-LE 的 BOM 开头，必须先判 UTF-32。
_BOMS: tuple[tuple[bytes, str], ...] = (
    (codecs.BOM_UTF32_LE, "utf-32-le"),
    (codecs.BOM_UTF32_BE, "utf-32-be"),
    (codecs.BOM_UTF8, "utf-8-sig"),
    (codecs.BOM_UTF16_LE, "utf-16-le"),
    (codecs.BOM_UTF16_BE, "utf-16-be"),
)

_TEXT_CANDIDATES: tuple[str, ...] = ("utf-8", "gb18030", "cp1252")

# 文本中允许出现的控制字符：\t \n \v \f \r
_ALLOWED_CTRL = frozenset({0x09, 0x0A, 0x0B, 0x0C, 0x0D})


def _utf16ish(head: bytes) -> bool:
    """无 BOM 的 UTF-16/32 文本：NUL 集中在固定奇偶位，另一半基本可打印。

    Windows 上不少日志/PowerShell 输出是无 BOM 的 UTF-16，若一律按二进制跳过，
    这些文件永远搜不到（NUL 是 UTF-16 里 ASCII 字符的高位字节，不是二进制证据）。
    """
    sample = head[:512]
    if len(sample) < 8:
        return False
    nul = [i for i, b in enumerate(sample) if b == 0]
    if len(nul) < 4:
        return False
    even = sum(1 for i in nul if i % 2 == 0)
    odd = len(nul) - even
    if max(even, odd) / len(nul) < 0.9:
        return False
    parity = 0 if even >= odd else 1        # NUL 所在的那个字节是高位字节
    other = sample[parity ^ 1::2]           # 另一半才应该是真字符
    if not other:
        return False
    printable = sum(1 for b in other if 0x20 <= b < 0x7F or b in (0x09, 0x0A, 0x0D))
    return printable / len(other) >= 0.85


def sniff_is_binary(head: bytes) -> bool:
    """判断一段文件开头字节是否像二进制。

    规则：
    1. 带 UTF-8/16/32 BOM → 文本；
    2. 含 NUL → 二进制，除非它看起来是无 BOM 的 UTF-16/32；
    3. 其余按不可打印控制字符占比 > 30% 判二进制。
    """
    if not head:
        return False
    for bom, _enc in _BOMS:
        if head.startswith(bom):
            return False
    if b"\x00" in head:
        return not _utf16ish(head)
    sample = head[:_SNIFF_SIZE]
    weird = 0
    for b in sample:
        if b < 0x20 and b not in _ALLOWED_CTRL:
            weird += 1
        elif b == 0x7F:
            weird += 1
    return weird / max(1, len(sample)) > 0.30


def decode_bytes(data: bytes, forced: Optional[str] = None) -> tuple[str, str]:
    """解码字节流，返回 ``(文本, 编码标签)``。

    ``forced`` 指定编码时优先使用（失败则回退自动探测）。
    编码标签在兜底解码时会带 ``?`` 后缀（如 ``utf-8?``），便于用户定位乱码文件。
    """
    if forced:
        try:
            enc = forced
            text = data.decode(enc)
            if enc.lower().replace("-", "") in ("utf8", "utf8sig") and text.startswith("\ufeff"):
                text = text[1:]
            return text, forced
        except (LookupError, UnicodeDecodeError):
            pass  # 回退自动探测

    for bom, enc in _BOMS:
        if data.startswith(bom):
            try:
                text = data.decode(enc)
                if text.startswith("\ufeff"):
                    text = text[1:]
                return text, enc
            except UnicodeDecodeError:
                break

    for cand in _TEXT_CANDIDATES:
        try:
            return data.decode(cand), cand
        except UnicodeDecodeError:
            continue
    return data.decode("utf-8", errors="replace"), "utf-8?"


def split_lines(text: str) -> list[str]:
    """按 ``\n``（并归一化 ``\r\n`` / ``\r``）拆行；文件末尾换行不产生多余空行。"""
    if not text:
        return []
    norm = text.replace("\r\n", "\n").replace("\r", "\n")
    lines = norm.split("\n")
    if lines and lines[-1] == "":
        lines.pop()
    return lines


def read_lines(path: str, forced: Optional[str] = None, max_bytes: Optional[int] = None) -> tuple[list[str], str, int, bool]:
    """读取文件并拆行。

    返回 ``(行列表, 编码标签, 读取字节数, 是否被 max_bytes 截断)``。
    """
    size = os.path.getsize(path)
    limit = None if max_bytes is None else max(0, int(max_bytes))
    with open(path, "rb") as fh:
        if limit is not None and size > limit:
            data = fh.read(limit)
            truncated = True
        else:
            data = fh.read()
            truncated = False
    text, enc = decode_bytes(data, forced)
    if truncated:
        # 截断可能把最后一行切成半截，丢掉以免行号/内容误导用户
        cut = text.rfind("\n")
        if cut >= 0:
            text = text[:cut]
    return split_lines(text), enc, len(data), truncated


@dataclass
class Window:
    """某文件 ``center_line`` 附近的上下文窗口。"""

    path: str
    lines: tuple[tuple[int, str], ...] = ()
    encoding: str = ""
    total_lines: int = 0
    first_line: int = 0
    last_line: int = 0
    center_line: int = 0
    truncated: bool = False  # 文件过大只读了开头
    error: Optional[str] = None

    @property
    def ok(self) -> bool:
        return self.error is None

    def as_dict(self) -> dict:
        return {
            "path": self.path,
            "encoding": self.encoding,
            "total_lines": self.total_lines,
            "first_line": self.first_line,
            "last_line": self.last_line,
            "center_line": self.center_line,
            "truncated": self.truncated,
            "error": self.error,
            "lines": [{"line": n, "text": t} for n, t in self.lines],
        }


class TextCache:
    """按 ``(路径, mtime, 体积)`` 缓存解码结果的 LRU。"""

    def __init__(self, capacity: int = 8) -> None:
        self.capacity = max(1, capacity)
        self._data: "OrderedDict[str, tuple[float, int, list[str], str]]" = OrderedDict()

    def lines(self, path: str, forced: Optional[str] = None, max_bytes: Optional[int] = None) -> tuple[list[str], str, bool]:
        """返回 ``(行列表, 编码标签, 是否截断)``，命中缓存则不重复读盘。"""
        st = os.stat(path)
        key = os.path.abspath(path)
        stamp = (st.st_mtime, st.st_size)
        cached = self._data.get(key)
        if cached and cached[0] == stamp[0] and cached[1] == stamp[1] and max_bytes is None:
            self._data.move_to_end(key)
            return cached[2], cached[3], False
        lines, enc, _read, truncated = read_lines(path, forced, max_bytes)
        if max_bytes is None:
            self._data[key] = (stamp[0], stamp[1], lines, enc)
            self._data.move_to_end(key)
            while len(self._data) > self.capacity:
                self._data.popitem(last=False)
        return lines, enc, truncated

    def clear(self) -> None:
        self._data.clear()

    def __len__(self) -> int:
        return len(self._data)


def read_window(
    path: str,
    center_line: int,
    before: int = 10,
    after: int = 10,
    *,
    forced: Optional[str] = None,
    max_bytes: Optional[int] = None,
    cache: Optional[TextCache] = None,
    max_line_display: int = MAX_LINE_DISPLAY,
) -> Window:
    """取 ``center_line`` 上下 ``before``/``after`` 行（R3）。

    窗口自动裁剪到 ``[1, total_lines]``：文件首部/尾部的匹配不会出现越界或空行。
    """
    before = max(0, int(before))
    after = max(0, int(after))
    center_line = max(1, int(center_line))
    try:
        lines, enc, truncated = (cache or TextCache()).lines(path, forced, max_bytes)
    except FileNotFoundError:
        return Window(path=path, error="文件已不存在，无法预览")
    except PermissionError:
        return Window(path=path, error="没有权限读取该文件")
    except OSError as exc:
        return Window(path=path, error=f"读取失败：{exc.strerror or exc}")

    total = len(lines)
    if total == 0:
        return Window(path=path, encoding=enc, total_lines=0, error="文件为空" if not truncated else None)

    first = max(1, center_line - before)
    last = min(total, center_line + after)
    shown: list[tuple[int, str]] = []
    for no in range(first, last + 1):
        text = lines[no - 1]
        if max_line_display and len(text) > max_line_display:
            text = text[:max_line_display] + f"…[行已截断，共 {len(lines[no - 1])} 字符]"
        shown.append((no, text))
    return Window(
        path=path,
        lines=tuple(shown),
        encoding=enc,
        total_lines=total,
        first_line=first,
        last_line=last,
        center_line=min(center_line, total),
        truncated=truncated,
    )

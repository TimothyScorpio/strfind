"""StrFind —— 桌面字符串查找工具（指定目录 / 关键字 / 匹配数量 / ±N 行预览 / 右键打开方式）。"""

from __future__ import annotations

__version__ = "1.0.1"
__all__ = ["__version__", "SearchEngine", "SearchOptions", "main"]


def __getattr__(name: str):  # 惰性导出，避免导入包时拉起 argparse/tkinter
    if name in ("SearchEngine",):
        from .engine import SearchEngine

        return SearchEngine
    if name in ("SearchOptions", "FileHit", "LineHit", "SearchStats", "SearchError"):
        from . import models

        return getattr(models, name)
    if name == "main":
        from .cli import main

        return main
    raise AttributeError(name)

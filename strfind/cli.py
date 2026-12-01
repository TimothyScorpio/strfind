"""命令行入口：``--cli`` 无界面模式（用于自动化验证 / 脚本集成）与 GUI 启动。

示例::

    python -m strfind                                   # 打开 GUI
    python -m strfind --cli --root . --query TODO       # 终端搜索
    python -m strfind --cli --root . --query "class\\s+Foo" --regex --json
"""

from __future__ import annotations

import argparse
import json
import os
import sys
import threading
from typing import Optional

from . import __version__
from .engine import SearchEngine
from .models import SearchError, SearchOptions, parse_glob_list
from .textutil import TextCache, read_window


def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(
        prog="strfind",
        description="StrFind 字符串查找工具：指定目录搜索字符串，显示匹配数量与上下 N 行预览。",
    )
    mode = p.add_mutually_exclusive_group()
    mode.add_argument("--cli", action="store_true", help="无界面模式（默认打开 GUI）")
    mode.add_argument("--gui", action="store_true", help="显式打开 GUI")

    p.add_argument("--root", "--dir", dest="root", default=None, help="搜索目录 (R1)")
    p.add_argument("--query", "--str", dest="query", default=None, help="要搜索的字符串/正则 (R2)")
    p.add_argument("--case", action="store_true", help="区分大小写")
    p.add_argument("--word", action="store_true", help="全词匹配")
    p.add_argument("--regex", action="store_true", help="把关键字当作正则表达式")

    p.add_argument("--include", default="", help="仅这些文件，如 '*.py,*.md'")
    p.add_argument("--exclude", default="", help="排除这些文件，如 '*.min.js'")
    p.add_argument("--exclude-dir", action="append", default=None, help="追加要跳过的目录名，可多次")
    p.add_argument("--no-recursive", action="store_true", help="不递归子目录")
    p.add_argument("--include-binary", action="store_true", help="不跳过二进制文件")
    p.add_argument("--max-mb", type=float, default=10.0, help="单文件体积上限 MB（默认 10）")
    p.add_argument("--max-files", type=int, default=0, help="最多返回多少个匹配文件，0=不限")
    p.add_argument("--encoding", default=None, help="强制编码，如 gbk / utf-8（默认自动）")
    p.add_argument("--workers", type=int, default=0, help="并行线程数，0=自动")

    p.add_argument("-C", "--context", type=int, default=10, help="上下各显示 N 行（默认 10, R3）")
    p.add_argument("--context-before", type=int, default=None, help="只覆盖上方行数")
    p.add_argument("--context-after", type=int, default=None, help="只覆盖下方行数")

    p.add_argument("--json", action="store_true", help="输出 JSON（含上下文字符串，便于程序断言）")
    p.add_argument("--show-context", action="store_true", help="文本模式下打印上下文行")
    p.add_argument("--max-hits", type=int, default=20, help="每个文件最多展开多少个匹配点（默认 20）")
    p.add_argument("--top", type=int, default=0, help="文本模式最多显示多少个文件，0=全部")
    p.add_argument("--no-ignore-config", action="store_true", help="不使用默认排除目录（含 .git/node_modules 等）")
    p.add_argument("--selfcheck", action="store_true",
                   help="自检：引擎搜索、界面构建能否正常，退出码 0 表示通过")
    p.add_argument("--selfcheck-json", default=None, metavar="PATH",
                   help="把自检结果写入这个 JSON 文件（打包产物的自动化验证用）")
    p.add_argument("--version", action="version", version=f"StrFind {__version__}")
    return p


def options_from_args(args: argparse.Namespace) -> SearchOptions:
    from .models import DEFAULT_EXCLUDE_DIRS

    exclude_dirs = tuple(DEFAULT_EXCLUDE_DIRS)
    if args.no_ignore_config:
        exclude_dirs = ("$recycle.bin", "system volume information")
    if args.exclude_dir:
        exclude_dirs = tuple(exclude_dirs) + tuple(d for d in args.exclude_dir if d)

    before = args.context_before if args.context_before is not None else args.context
    after = args.context_after if args.context_after is not None else args.context
    return SearchOptions(
        root=os.path.abspath(args.root),
        query=args.query,
        case_sensitive=args.case,
        whole_word=args.word,
        use_regex=args.regex,
        context_before=max(0, before),
        context_after=max(0, after),
        include_globs=parse_glob_list(args.include),
        exclude_globs=parse_glob_list(args.exclude),
        exclude_dirs=exclude_dirs,
        recursive=not args.no_recursive,
        skip_binary=not args.include_binary,
        max_file_mb=max(0.001, args.max_mb),
        encoding=args.encoding,
        max_files=max(0, args.max_files),
        workers=max(0, args.workers),
    )


def run_cli(args: argparse.Namespace) -> int:
    if not args.root or not os.path.isdir(args.root):
        print(f"错误：目录不存在 —— {args.root!r}（用 --root 指定搜索目录）", file=sys.stderr)
        return 2
    if not args.query:
        print("错误：缺少搜索内容 —— 用 --query 指定字符串", file=sys.stderr)
        return 2

    opts = options_from_args(args)
    try:
        engine = SearchEngine(opts)
    except SearchError as exc:
        print(f"错误：{exc}", file=sys.stderr)
        return 2

    hits: list = []
    stop = threading.Event()
    try:
        stats = engine.search(on_file=lambda hit: hits.append(hit), cancel=stop)
    except SearchError as exc:
        print(f"错误：{exc}", file=sys.stderr)
        return 2

    hits.sort(key=lambda h: (-h.occurrences, h.path.lower()))
    files_out = hits[: args.top] if args.top and args.top > 0 else hits

    if args.json:
        payload = {
            "root": opts.root,
            "query": opts.query,
            "mode": opts.describe(),
            "options": {
                "context_before": opts.context_before,
                "context_after": opts.context_after,
                "include": list(opts.include_globs),
                "exclude": list(opts.exclude_globs),
                "recursive": opts.recursive,
            },
            "stats": stats.as_dict(),
            "files": [_file_to_json(h, opts, args.max_hits) for h in files_out],
        }
        json.dump(payload, sys.stdout, ensure_ascii=False, indent=2)
        sys.stdout.write("\n")
        return 0

    bar = "─" * 78
    print(bar)
    print(f"目录  : {opts.root}")
    print(f"关键字: {opts.query!r}   模式: {opts.describe()}")
    if opts.include_globs or opts.exclude_globs:
        print(f"过滤  : include={list(opts.include_globs) or '全部'}  exclude={list(opts.exclude_globs) or '无'}")
    print(bar)

    if not hits:
        print(f"未找到匹配（已扫描 {stats.files_scanned} 个文件）")
    for hit in files_out:
        rel = _relpath(hit.path, opts.root)
        print(f"\n◆ {rel}    匹配 {hit.occurrences} 处 / {hit.hit_lines} 行   [{hit.encoding}]")
        shown = hit.hits[: max(1, args.max_hits)]
        cache = TextCache(capacity=1)
        for line_hit in shown:
            print(f"  ▸ 行 {line_hit.line_no:<6} ×{line_hit.count}  {line_hit.excerpt}")
            if args.show_context:
                win = read_window(
                    hit.path,
                    line_hit.line_no,
                    opts.context_before,
                    opts.context_after,
                    forced=opts.encoding,
                    cache=cache,
                )
                if win.error:
                    print(f"      ⚠ {win.error}")
                    continue
                print(f"      ┌─ 上下文 {win.first_line}-{win.last_line} / 共 {win.total_lines} 行")
                for no, text in win.lines:
                    mark = "▶" if no == line_hit.line_no else " "
                    print(f"      {mark} {no:>6} | {text}")
    if args.top and len(hits) > args.top:
        print(f"\n… 另有 {len(hits) - args.top} 个匹配文件未显示（--top 0 显示全部）")

    print("\n" + bar)
    line = (
        f"结果：{stats.files_matched} 个文件匹配，共 {stats.occurrences} 处，{stats.matched_lines} 行"
        f"（扫描 {stats.files_scanned} 个文件，{stats.bytes_read / 1048576:.1f} MB，{stats.elapsed_s:.2f}s）"
    )
    print(line)
    if stats.skipped:
        print(f"跳过：{stats.skipped} 个文件（二进制/空/超大）")
    if stats.errors:
        print(f"警告 {len(stats.errors)} 条：")
        for path, msg in stats.errors[:5]:
            print(f"   · {path}: {msg}")
    if stats.limit_reached:
        print(f"已触达 --max-files={opts.max_files} 上限")
    return 0


def _file_to_json(hit, opts: SearchOptions, max_hits: int = 20) -> dict:
    cache = TextCache(capacity=1)
    payload = hit.as_dict()
    payload["relpath"] = _relpath(hit.path, opts.root)
    shown = hit.hits[: max(1, max_hits)]
    windows = {}
    for line_hit in shown:
        win = read_window(
            hit.path,
            line_hit.line_no,
            opts.context_before,
            opts.context_after,
            forced=opts.encoding,
            cache=cache,
        )
        windows[str(line_hit.line_no)] = win.as_dict()
    payload["expanded_lines"] = [h.line_no for h in shown]
    payload["windows"] = windows
    return payload


def _relpath(path: str, root: str) -> str:
    try:
        return os.path.relpath(path, root)
    except ValueError:
        return path


def ensure_utf8_streams() -> None:
    """Windows 控制台默认 GBK，输出制表符/箭头等字符会 UnicodeEncodeError。"""
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding="utf-8", errors="replace")  # type: ignore[attr-defined]
        except (AttributeError, ValueError):
            pass




def run_selfcheck(args: argparse.Namespace) -> int:
    """自检：在**当前这个可执行体**里真跑一遍关键路径。

    单文件 / exe 最容易出的问题是"能启动但一用就崩"——素材在 zip 里读不到、临时目录不可写、
    打包漏了 tkinter。这些都不是看体积能发现的，所以做成命令，让打包脚本能自动判定成败。
    """
    import shutil
    import tempfile

    report = {
        "ok": True,
        "version": __version__,
        "python": sys.version.split()[0],
        "frozen": bool(getattr(sys, "frozen", False)),
        "meipass": getattr(sys, "_MEIPASS", None),
        "argv0": sys.argv[0] if sys.argv else "",
        "checks": [],
    }

    def dump() -> None:
        """边跑边落盘：pythonw 下没有控制台，卡在哪一项要能从文件里看出来。"""
        if not args.selfcheck_json:
            return
        try:
            with open(args.selfcheck_json, "w", encoding="utf-8") as fh:
                fh.write(json.dumps(report, ensure_ascii=False, indent=2) + chr(10))
                fh.flush()
                os.fsync(fh.fileno())
        except OSError as exc:
            print("自检结果写盘失败：", exc, file=sys.stderr)

    def check(name, fn_):
        report["checks"].append({"name": name, "ok": False, "detail": "运行中…"})
        dump()
        try:
            report["checks"][-1].update(ok=True, detail=str(fn_()))
        except Exception as exc:                      # noqa: BLE001 - 自检要把异常记下来
            report["ok"] = False
            report["checks"][-1]["detail"] = f"{type(exc).__name__}: {exc}"
        dump()

    def work_root() -> str:
        """临时工作区：优先当前目录（沙箱里 %TEMP% 常不可写），退到系统临时目录。"""
        for base in (os.getcwd(), tempfile.gettempdir()):
            cand = os.path.join(base, ".strfind-selfcheck")
            try:
                os.makedirs(cand, exist_ok=True)
                probe = os.path.join(cand, "probe.txt")
                with open(probe, "w", encoding="utf-8") as fh:
                    fh.write("ok")
                os.remove(probe)
                return cand
            except OSError:
                continue
        raise RuntimeError("找不到可写的临时目录")

    def engine_ok():
        import shutil as _sh

        work = work_root()
        try:
            with open(os.path.join(work, "样本 文件.txt"), "w", encoding="utf-8") as fh:
                fh.write("第一行 TODO 待办\n中文 TODO 第二处\n没有关键字\n")
            hits = []
            stats = SearchEngine(SearchOptions(root=work, query="TODO")).search(on_file=hits.append)
            if stats.occurrences != 2 or stats.files_matched != 1:
                raise AssertionError(f"搜索结果不对：{stats.as_dict()}")
            return f"{stats.occurrences} 处 / {stats.files_matched} 文件 / 编码 {hits[0].encoding}"
        finally:
            _sh.rmtree(work, ignore_errors=True)

    def gui_ok():
        import tkinter as tk

        from strfind.config import Config
        from strfind.ui.main_window import MainWindow

        root = tk.Tk()
        root.withdraw()
        try:
            app = MainWindow(root, Config(os.path.join(work_root(), "selfcheck-cfg.json")))
            for _ in range(12):            # 跑几轮消息循环，让 _drain / 线程有机会暴露问题
                root.update()
            win = app._show_about()
            try:
                root.update()
                if not win.winfo_children():
                    raise AssertionError("关于对话框没有内容")
            finally:
                try:
                    win.destroy()
                except tk.TclError:
                    pass
            app._closing = True
            app._cancel.set()
            worker = getattr(app, "_thread", None)
            if worker is not None and worker.is_alive():
                worker.join(2.0)
            return "窗口与关于对话框正常"
        finally:
            try:
                root.destroy()
            except tk.TclError:
                pass

    check("引擎搜索（含中文名文件与中文编码）", engine_ok)
    check("界面构建与关于对话框", gui_ok)

    text = json.dumps(report, ensure_ascii=False, indent=2)
    print(text)
    dump()
    return 0 if report["ok"] else 1


def main(argv: Optional[list[str]] = None) -> int:
    ensure_utf8_streams()
    parser = build_parser()

    args = parser.parse_args(argv)

    if args.selfcheck or args.selfcheck_json:
        # 只给 --selfcheck-json 也算自检：否则它会静默进入 GUI 模式，
        # 在无人值守下看起来就像"进程卡死不退出"。
        return run_selfcheck(args)
    if args.cli or args.query or args.root:
        if args.gui:  # --gui 覆盖
            return _run_gui(args)
        if not (args.query or args.root):
            parser.print_help()
            return 2
        return run_cli(args)
    return _run_gui(args)


def _run_gui(args: argparse.Namespace) -> int:
    from .ui.main_window import run_gui

    return run_gui(root=args.root, query=args.query)

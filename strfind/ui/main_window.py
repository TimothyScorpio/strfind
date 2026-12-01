"""主窗口：搜索栏 + 文件列表(匹配数) + 匹配列表 + ±N 行预览 + 右键"打开方式"。

交互链：``搜索`` → 后台线程扫描（流式入队）→ ``_drain`` 批量刷新 Treeview
→ 选文件 → 展示匹配列表 → 选匹配 → 渲染 ±N 行预览 → 右键 → 菜单动作。
"""

from __future__ import annotations

import os
import queue
import sys
import threading
import tkinter as tk
from tkinter import filedialog, messagebox, ttk
from typing import Optional

from ..config import Config
from ..engine import SearchEngine
from ..models import FileHit, SearchError, SearchOptions, SearchStats, parse_glob_list
from ..opener import (
    AppSpec,
    detect_apps,
    launch,
    launch_default,
    launch_open_as_dialog,
    launch_reveal,
    launch_terminal,
    spec_from_dict,
)
from ..textutil import TextCache, read_window
from . import menu as M
from .theme import COLORS, apply_style, make_fonts

APP_TITLE = "StrFind 字符串查找"

FILE_COLS = ("name", "occ", "lines", "path")
HIT_COLS = ("line", "count", "text")


class MainWindow:
    """StrFind 主窗口（R1–R5 的界面实现）。"""

    def __init__(
        self,
        root: tk.Tk,
        config: Optional[Config] = None,
        initial_root: Optional[str] = None,
        initial_query: Optional[str] = None,
    ) -> None:
        self.root = root
        self.config = config or Config()
        self.fonts = make_fonts(root)
        apply_style(root, self.fonts)

        self._queue: "queue.Queue[tuple[str, object]]" = queue.Queue()
        self._cancel = threading.Event()
        self._thread: Optional[threading.Thread] = None
        self._running = False
        self._pending_files: list[FileHit] = []
        self._hits: dict[str, FileHit] = {}
        self._rows: dict[str, str] = {}
        self._path_iid: dict[str, str] = {}
        self._stats: Optional[SearchStats] = None
        self._apps: list[AppSpec] = []
        self._engine: Optional[SearchEngine] = None
        self._pattern = None
        self._cache = TextCache(capacity=int(self.config.get("cache_capacity", 8) or 8))
        self._current_file: Optional[str] = None
        self._current_line: Optional[int] = None
        self._preview_lines: list[tuple[int, int]] = []  # (tk 行号, 文件行号)
        self._menu_ctx = M.MenuContext(path="")
        self._sort_state = {"col": "occ", "reverse": True}
        self._sort_pending = False
        self._closing = False

        self._build_vars()
        self._build_widgets()
        self._build_menu()
        self._bind()
        self._restore_window()
        self._load_apps(async_run=True)

        if initial_root:
            self.root_var.set(initial_root)
        if initial_query:
            self.query_var.set(initial_query)
            self.root.after(80, self.start_search)

        self.root.after(60, self._drain)
        self._update_status()

    # ------------------------------------------------------------------ #
    # 变量与控件
    # ------------------------------------------------------------------ #
    def _build_vars(self) -> None:
        opt = self.config.options
        recent_dirs = self.config.get("recent_dirs", [])
        self.root_var = tk.StringVar(value=recent_dirs[0] if recent_dirs else os.getcwd())
        self.query_var = tk.StringVar(value="")
        self.include_var = tk.StringVar(value=opt.get("include", ""))
        self.exclude_var = tk.StringVar(value=opt.get("exclude", ""))
        self.case_var = tk.BooleanVar(value=bool(opt.get("case_sensitive")))
        self.word_var = tk.BooleanVar(value=bool(opt.get("whole_word")))
        self.regex_var = tk.BooleanVar(value=bool(opt.get("use_regex")))
        self.recursive_var = tk.BooleanVar(value=bool(opt.get("recursive", True)))
        self.binary_var = tk.BooleanVar(value=bool(opt.get("skip_binary", True)))
        self.ctx_var = tk.IntVar(value=int(opt.get("context_before", 10)))
        self.maxmb_var = tk.DoubleVar(value=float(opt.get("max_file_mb", 10.0)))

    def _build_widgets(self) -> None:
        self.root.title(APP_TITLE)
        self.root.columnconfigure(0, weight=1)
        self.root.rowconfigure(2, weight=1)

        top = ttk.Frame(self.root, padding=(8, 6, 8, 2))
        top.grid(row=0, column=0, sticky="nsew")
        top.columnconfigure(1, weight=1)

        # --- 第 1 行：目录 (R1) ---
        ttk.Label(top, text="目录:").grid(row=0, column=0, sticky="w")
        self.root_entry = ttk.Entry(top, textvariable=self.root_var)
        self.root_entry.grid(row=0, column=1, sticky="ew", padx=(4, 4))
        self.browse_btn = ttk.Button(top, text="浏览…", command=self.browse_directory, width=8)
        self.browse_btn.grid(row=0, column=2, sticky="e")
        self.recent_btn = ttk.Menubutton(top, text="历史 ▾", width=7)
        self.recent_btn.grid(row=0, column=3, sticky="e", padx=(4, 0))
        self.recent_menu = tk.Menu(self.recent_btn, tearoff=0)
        self.recent_btn.configure(menu=self.recent_menu)
        self.recent_menu.configure(postcommand=self._fill_recent_menu)

        # --- 第 2 行：关键字 + 选项 (R2) ---
        row2 = ttk.Frame(top)
        row2.grid(row=1, column=0, columnspan=4, sticky="ew", pady=(5, 0))
        row2.columnconfigure(1, weight=1)
        ttk.Label(row2, text="字符串:").grid(row=0, column=0, sticky="w")
        self.query_entry = ttk.Entry(row2, textvariable=self.query_var, font=self.fonts["ui"])
        self.query_entry.grid(row=0, column=1, sticky="ew", padx=(4, 6))
        self.query_entry.focus_set()
        for i, (text, var) in enumerate(
            (("区分大小写", self.case_var), ("全词", self.word_var), ("正则", self.regex_var))
        ):
            ttk.Checkbutton(row2, text=text, variable=var).grid(row=0, column=2 + i, sticky="w")
        self.ctx_label = ttk.Label(row2, text="上下")
        self.ctx_label.grid(row=0, column=6, sticky="e", padx=(10, 2))
        # Tk 8.6 的 ttk 没有 Spinbutton，只能用一个外观贴近的 tk.Spinbox
        self.ctx_spin = tk.Spinbox(
            row2,
            from_=0,
            to=200,
            textvariable=self.ctx_var,
            width=4,
            justify="center",
            relief="flat",
            highlightthickness=1,
            highlightbackground=COLORS["border"],
            font=self.fonts["ui"],
        )
        self.ctx_spin.grid(row=0, column=7, sticky="w")
        ttk.Label(row2, text="行预览").grid(row=0, column=8, sticky="w", padx=(2, 10))
        self.search_btn = ttk.Button(row2, text="搜索 (F5)", command=self.start_search, width=11,
                                     style="Accent.TButton")
        self.search_btn.grid(row=0, column=9, sticky="e")
        self.stop_btn = ttk.Button(row2, text="停止", command=self.stop_search, width=7, state="disabled")
        self.stop_btn.grid(row=0, column=10, sticky="e", padx=(4, 0))

        # --- 第 3 行：过滤器 ---
        row3 = ttk.Frame(top)
        row3.grid(row=2, column=0, columnspan=4, sticky="ew", pady=(5, 0))
        row3.columnconfigure(1, weight=1)
        row3.columnconfigure(3, weight=1)
        ttk.Label(row3, text="仅包含:").grid(row=0, column=0, sticky="w")
        ttk.Entry(row3, textvariable=self.include_var).grid(row=0, column=1, sticky="ew", padx=(4, 10))
        ttk.Label(row3, text="排除文件:").grid(row=0, column=2, sticky="w")
        ttk.Entry(row3, textvariable=self.exclude_var).grid(row=0, column=3, sticky="ew", padx=(4, 10))
        ttk.Checkbutton(row3, text="递归子目录", variable=self.recursive_var).grid(row=0, column=4, sticky="w")
        ttk.Checkbutton(row3, text="跳过二进制", variable=self.binary_var).grid(row=0, column=5, sticky="w")

        # --- 中间：文件列表 | (匹配列表 / 预览) ---
        paned = ttk.Panedwindow(self.root, orient="horizontal")
        paned.grid(row=2, column=0, sticky="nsew", padx=(8, 8), pady=(6, 0))
        self.paned = paned

        left = ttk.Labelframe(paned, text="匹配的文件")
        paned.add(left, weight=1)
        left.rowconfigure(0, weight=1)
        left.columnconfigure(0, weight=1)
        self.file_tree = ttk.Treeview(
            left, columns=FILE_COLS, show="headings", selectmode="browse", height=10
        )
        for col, text, width, anchor in (
            ("name", "文件", 260, "w"),
            ("occ", "匹配数", 70, "e"),
            ("lines", "命中行", 70, "e"),
            ("path", "所在目录", 220, "w"),
        ):
            self.file_tree.heading(col, text=text, command=lambda c=col: self.sort_files(c))
            self.file_tree.column(col, width=width, anchor=anchor, stretch=(col in ("name", "path")))
        self.file_tree.grid(row=0, column=0, sticky="nsew")
        fsb = ttk.Scrollbar(left, orient="vertical", command=self.file_tree.yview)
        fsb.grid(row=0, column=1, sticky="ns")
        self.file_tree.configure(yscrollcommand=fsb.set)

        right = ttk.Panedwindow(paned, orient="vertical")
        paned.add(right, weight=2)
        self.right_paned = right

        hitframe = ttk.Labelframe(right, text="匹配位置（双击打开 / 右键更多）")
        right.add(hitframe, weight=1)
        hitframe.rowconfigure(0, weight=1)
        hitframe.columnconfigure(0, weight=1)
        self.hit_tree = ttk.Treeview(hitframe, columns=HIT_COLS, show="headings", height=7)
        for col, text, width, anchor in (
            ("line", "行号", 68, "e"),
            ("count", "次数", 56, "e"),
            ("text", "行内容", 700, "w"),
        ):
            self.hit_tree.heading(col, text=text)
            self.hit_tree.column(col, width=width, anchor=anchor, stretch=(col == "text"))
        self.hit_tree.grid(row=0, column=0, sticky="nsew")
        hsb = ttk.Scrollbar(hitframe, orient="vertical", command=self.hit_tree.yview)
        hsb.grid(row=0, column=1, sticky="ns")
        self.hit_tree.configure(yscrollcommand=hsb.set)

        prevframe = ttk.Labelframe(right, text="上下文预览")
        right.add(prevframe, weight=3)
        prevframe.rowconfigure(0, weight=1)
        prevframe.columnconfigure(0, weight=1)
        self.preview_head = ttk.Label(prevframe, text="选择一个匹配以查看上下文", style="Muted.TLabel")
        self.preview_head.grid(row=0, column=0, columnspan=2, sticky="ew")
        self.preview = tk.Text(
            prevframe,
            wrap="none",
            borderwidth=0,
            highlightthickness=1,
            highlightbackground=COLORS["border"],
            bg=COLORS["code_bg"],
            fg=COLORS["code_ctx"],
            font=self.fonts["mono"],
            padx=8,
            pady=6,
            selectbackground=COLORS["tree_sel"],
            insertbackground=COLORS["text"],
            state="disabled",
        )
        self.preview.grid(row=1, column=0, sticky="nsew")
        pv_x = ttk.Scrollbar(prevframe, orient="horizontal", command=self.preview.xview)
        pv_x.grid(row=2, column=0, sticky="ew")
        pv_y = ttk.Scrollbar(prevframe, orient="vertical", command=self.preview.yview)
        pv_y.grid(row=1, column=1, sticky="ns")
        self.preview.configure(xscrollcommand=pv_x.set, yscrollcommand=pv_y.set)
        self._configure_preview_tags()

        # --- 状态栏 ---
        status = ttk.Frame(self.root)
        status.grid(row=3, column=0, sticky="ew")
        status.columnconfigure(0, weight=1)
        self.status_var = tk.StringVar(value="就绪")
        self.status_label = ttk.Label(status, textvariable=self.status_var, style="Status.TLabel")
        self.status_label.grid(row=0, column=0, sticky="w")
        self._base_hint = ("右键命中文件 → 打开方式 | Enter 预览 | Ctrl+Enter 定位到行"
                           " | Ctrl+Shift+C 复制路径")
        self.hint_label = ttk.Label(status, text=self._base_hint, style="Muted.TLabel")
        self.hint_label.grid(row=0, column=1, sticky="e")

    def _configure_preview_tags(self) -> None:
        p = self.preview
        p.tag_configure("lineno", foreground=COLORS["code_lineno"])
        p.tag_configure("ctx", foreground=COLORS["code_ctx"])
        p.tag_configure("hitline", background=COLORS["code_hitline"])
        p.tag_configure("mark", background=COLORS["code_match"], foreground="#241700")
        p.tag_configure("sep", foreground=COLORS["code_sep"])
        p.tag_configure("head", background=COLORS["code_head_bg"], foreground=COLORS["text"])
        p.tag_configure("warn", foreground=COLORS["danger"])

    def _build_menu(self) -> None:
        menubar = tk.Menu(self.root)
        file_menu = tk.Menu(menubar, tearoff=0)
        file_menu.add_command(label="选择目录…", command=self.browse_directory, accelerator="Ctrl+O")
        self.dir_history_menu = tk.Menu(file_menu, tearoff=0)
        self.dir_history_menu.configure(postcommand=self._fill_recent_menu)
        file_menu.add_cascade(label="最近目录", menu=self.dir_history_menu)
        file_menu.add_separator()
        file_menu.add_command(label="复制当前文件路径", command=lambda: self._act(M.ACTION_COPY_PATH, None))
        file_menu.add_command(label="退出", command=self.on_close, accelerator="Alt+F4")
        menubar.add_cascade(label="文件", menu=file_menu)

        help_menu = tk.Menu(menubar, tearoff=0)
        help_menu.add_command(label="使用说明", command=self._show_help)
        help_menu.add_command(label="关于 StrFind", command=self._show_about)
        menubar.add_cascade(label="帮助", menu=help_menu)
        self.root.configure(menu=menubar)

        # 右键菜单：结构在弹出时按当前上下文重建
        self.ctx_menu = tk.Menu(self.root, tearoff=0)
        self.ctx_menu.configure(postcommand=self._fill_ctx_menu)

    def _bind(self) -> None:
        self.root.bind("<F5>", lambda e: self.start_search())
        self.root.bind("<Control-o>", lambda e: self.browse_directory())
        self.root.bind("<Escape>", lambda e: self.stop_search())
        self.root.bind("<Control-f>", lambda e: (self.query_entry.focus_set(), "break"))
        self.query_entry.bind("<Return>", lambda e: self.start_search())
        self.root_entry.bind("<Return>", lambda e: self.start_search())
        self.root.bind("<Control-Shift-C>", lambda e: self._act(M.ACTION_COPY_PATH, None))

        self.file_tree.bind("<<TreeviewSelect>>", self._on_file_selected)
        self.file_tree.bind("<Double-1>", lambda e: self._open_current_with_last_app())
        self.file_tree.bind("<Button-3>", lambda e: self._popup_menu(e, self.file_tree, kind="file"))
        self.file_tree.bind("<Return>", lambda e: self._open_current_with_last_app())
        self.file_tree.bind("<Control-Return>", lambda e: self._act(M.ACTION_LOCATE, None))

        self.hit_tree.bind("<<TreeviewSelect>>", self._on_hit_selected)
        self.hit_tree.bind("<Double-1>", lambda e: self._open_current_with_last_app())
        self.hit_tree.bind("<Button-3>", lambda e: self._popup_menu(e, self.hit_tree, kind="hit"))
        self.hit_tree.bind("<Return>", lambda e: self._show_selected_hit())
        self.hit_tree.bind("<Control-Return>", lambda e: self._act(M.ACTION_LOCATE, None))

        self.preview.bind("<Button-3>", lambda e: self._popup_menu(e, self.preview, kind="preview"))
        self.preview.bind("<Double-1>", lambda e: self._open_current_with_last_app())
        self.preview.bind("<Control-Return>", lambda e: self._act(M.ACTION_LOCATE, None))
        self.preview.bind("<Control-c>", lambda e: self._copy_selection())
        self.preview.bind("<Control-C>", lambda e: self._copy_selection())
        self.root.protocol("WM_DELETE_WINDOW", self.on_close)

    def _restore_window(self) -> None:
        w = self.config.window()
        width = int(w.get("width") or 1280)
        height = int(w.get("height") or 800)
        x, y = w.get("x"), w.get("y")
        geom = f"{width}x{height}" + (f"+{int(x)}+{int(y)}" if x is not None and y is not None else "")
        try:
            self.root.geometry(geom)
            if w.get("maximized"):
                self.root.state("zoomed")
        except tk.TclError:
            self.root.geometry(geom)
        try:
            self.right_paned.sashpos(0, int(height * 0.32))
            self.paned.sashpos(0, int(width * 0.42))
        except tk.TclError:
            pass

    # ------------------------------------------------------------------ #
    # 搜索
    # ------------------------------------------------------------------ #
    def collect_options(self) -> SearchOptions:
        return SearchOptions(
            root=os.path.abspath(os.path.expanduser(self.root_var.get().strip().strip('"'))),
            query=self.query_var.get(),
            case_sensitive=self.case_var.get(),
            whole_word=self.word_var.get(),
            use_regex=self.regex_var.get(),
            context_before=max(0, int(self.ctx_var.get())),
            context_after=max(0, int(self.ctx_var.get())),
            include_globs=parse_glob_list(self.include_var.get()),
            exclude_globs=parse_glob_list(self.exclude_var.get()),
            recursive=self.recursive_var.get(),
            skip_binary=self.binary_var.get(),
            max_file_mb=max(0.001, float(self.maxmb_var.get())),
        )

    def start_search(self) -> None:
        if self._running:
            return
        raw_root = self.root_var.get().strip().strip('"')
        if not raw_root:
            self._update_status("请先选择搜索目录", error=True)
            return
        root_abs = os.path.abspath(os.path.expanduser(raw_root))
        if not os.path.isdir(root_abs):
            self._update_status(f"目录不存在：{root_abs}", error=True)
            return
        opts = self.collect_options()
        if not opts.query:
            self._update_status("请输入要搜索的字符串", error=True)
            self.query_entry.focus_set()
            return
        try:
            engine = SearchEngine(opts)
        except SearchError as exc:
            self._update_status(str(exc), error=True)
            return

        self._persist(opts)
        self._cancel.clear()
        self._engine = engine
        self._pattern = engine.pattern
        self._clear_results()
        self._running = True
        self.search_btn.configure(state="disabled")
        self.stop_btn.configure(state="normal")
        self.root.title(f"StrFind — 搜索 {opts.query!r} @ {root_abs}")
        self._update_status(f"正在搜索：{root_abs} …")
        self._thread = threading.Thread(target=self._worker, args=(engine,), name="strfind-search",
                                        daemon=True)
        self._thread.start()

    def _worker(self, engine: SearchEngine) -> None:
        try:
            engine.search(
                on_file=lambda hit: self._queue.put(("file", hit)),
                on_progress=lambda stats: self._queue.put(("progress", stats)),
                cancel=self._cancel,
            )
            self._queue.put(("done", None))
        except SearchError as exc:
            self._queue.put(("error", str(exc)))
        except Exception as exc:  # pragma: no cover - 兜底
            self._queue.put(("error", f"内部错误：{exc!r}"))

    def stop_search(self) -> None:
        if self._running:
            self._cancel.set()
            self._update_status("正在停止…")

    def _drain(self) -> None:
        """UI 线程消费队列：批量插入，避免高频 Treeview 操作卡顿。"""
        if self._closing:
            return
        try:
            for _ in range(400):
                try:
                    kind, payload = self._queue.get_nowait()
                except queue.Empty:
                    break
                if kind == "file":
                    self._pending_files.append(payload)  # type: ignore[arg-type]
                elif kind == "progress":
                    self._stats = payload  # type: ignore[assignment]
                elif kind == "apps":
                    self._apps = list(payload)  # type: ignore[arg-type]
                    self._set_app_hint(len(self._apps))
                elif kind == "error":
                    self._finish_search()
                    self._update_status(str(payload), error=True)
                elif kind == "done":
                    self._finish_search()
        except tk.TclError:  # 窗口已销毁
            return
        if self._pending_files:
            self._insert_files(self._pending_files)
            self._pending_files.clear()
            self._update_status()
        if self._sort_pending and not self._running:
            self._sort_pending = False
            self.sort_files(keep=True)
        try:
            self.root.after(60, self._drain)
        except tk.TclError:  # 窗口已销毁：停止轮询，否则留下一串 "invalid command name" 
            return

    def _finish_search(self) -> None:
        if not self._running:
            return
        self._running = False
        self.search_btn.configure(state="normal")
        self.stop_btn.configure(state="disabled")
        # 排序放到本轮结果全部落地之后做，避免 done 先到、最后一批后插入导致乱序
        self._sort_pending = True
        stats = self._stats
        self._update_status()
        if stats is not None:
            self.root.title(
                f"StrFind — {stats.files_matched} 个文件 / {stats.occurrences} 处匹配"
            )
            if not stats.files_matched:
                self._update_status(f"未找到匹配（已扫描 {stats.files_scanned} 个文件）", warn=True)

    def _clear_results(self) -> None:
        for tree in (self.file_tree, self.hit_tree):
            for iid in tree.get_children():
                tree.delete(iid)
        self._hits.clear()
        self._rows.clear()
        self._path_iid.clear()
        self._pending_files.clear()
        self._current_file = None
        self._current_line = None
        self._stats = None
        self._set_preview_text("")
        self.preview_head.configure(text="选择一个匹配以查看上下文")

    # ------------------------------------------------------------------ #
    # 结果展示
    # ------------------------------------------------------------------ #
    def _insert_files(self, hits: list[FileHit]) -> None:
        tree = self.file_tree
        for hit in hits:
            if hit.path in self._path_iid:
                continue
            iid = f"f{len(self._rows) + 1}"
            self._path_iid[hit.path] = iid
            self._rows[iid] = hit.path
            self._hits[hit.path] = hit
            try:
                tree.insert(
                    "",
                    "end",
                    iid=iid,
                    values=(os.path.basename(hit.path), hit.occurrences, hit.hit_lines,
                            os.path.dirname(hit.path)),
                )
            except tk.TclError:
                return

    def sort_files(self, col=None, keep: bool = False) -> None:
        """点击表头排序；``keep=True`` 用于搜索结束后按当前排序重排。"""
        tree = self.file_tree
        col = col or self._sort_state.get("col", "occ")
        numeric = col in ("occ", "lines")
        if keep and col == self._sort_state.get("col"):
            reverse = self._sort_state.get("reverse", True)
        elif col == self._sort_state.get("col"):
            reverse = not self._sort_state.get("reverse", False)
        else:
            reverse = numeric
        self._sort_state = {"col": col, "reverse": reverse}
        idx = {"name": 0, "occ": 1, "lines": 2, "path": 3}[col]

        def key(iid):
            try:
                value = tree.item(iid, "values")[idx]
            except (tk.TclError, IndexError):
                value = ""
            if numeric:
                try:
                    return int(value)
                except (TypeError, ValueError):
                    return -1
            return str(value).lower()

        try:
            rows = sorted(tree.get_children(), key=key, reverse=reverse)
            for pos, iid in enumerate(rows):
                tree.move(iid, "", pos)
        except tk.TclError:
            return

    def _selected_file(self) -> Optional[str]:
        sel = self.file_tree.selection()
        if sel:
            return self._rows.get(sel[0])
        return self._current_file

    def _selected_hit(self) -> Optional[int]:
        sel = self.hit_tree.selection()
        if not sel:
            return self._current_line
        try:
            return int(self.hit_tree.set(sel[0], "line"))
        except (ValueError, KeyError, tk.TclError):
            return self._current_line

    def _on_file_selected(self, _event=None) -> None:
        path = self._selected_file()
        if not path or path not in self._hits:
            return
        self.show_file(path)

    def show_file(self, path: str, focus_line: Optional[int] = None) -> None:
        hit = self._hits.get(path)
        if hit is None:
            return
        self._current_file = path
        self._fill_hit_list(hit)
        line = focus_line or (hit.hits[0].line_no if hit.hits else 1)
        self.show_preview(path, line)

    def _fill_hit_list(self, hit: FileHit) -> None:
        tree = self.hit_tree
        for iid in tree.get_children():
            tree.delete(iid)
        for line_hit in hit.hits:
            tree.insert("", "end", iid=f"h{line_hit.line_no}",
                        values=(line_hit.line_no, line_hit.count, line_hit.excerpt))
        if hit.truncated_hits:
            tree.insert("", "end", iid="hmore",
                        values=("…", "", f"匹配过多，仅列出前 {len(hit.hits)} 行（总计 {hit.occurrences} 处）"))
        self.preview_head.configure(
            text=f"{os.path.basename(hit.path)}   匹配 {hit.occurrences} 处 / {hit.hit_lines} 行"
                 f"   编码 {hit.encoding}"
        )
        first = f"h{hit.hits[0].line_no}" if hit.hits else None
        if first and tree.exists(first):
            tree.selection_set(first)
            tree.see(first)

    def _on_hit_selected(self, _event=None) -> None:
        line = self._selected_hit()
        if self._current_file and line:
            self.show_preview(self._current_file, line)

    def _show_selected_hit(self) -> None:
        line = self._selected_hit()
        if self._current_file and line:
            self.show_preview(self._current_file, line)

    def show_preview(self, path: str, line_no: int) -> None:
        """渲染 ±N 行上下文（R3）。"""
        opts = self.collect_options()
        self._current_file, self._current_line = path, line_no
        win = read_window(
            path,
            line_no,
            opts.context_before,
            opts.context_after,
            cache=self._cache,
        )
        hit = self._hits.get(path)
        self._render_preview(path, win, hit)

    def _render_preview(self, path: str, win, hit: Optional[FileHit]) -> None:
        p = self.preview
        p.configure(state="normal")
        p.delete("1.0", "end")
        self._preview_lines = []

        occ = hit.occurrences if hit else 0
        lines_hit = hit.hit_lines if hit else 0
        head = (
            f"{path}\n  编码 {win.encoding or '?'} · 共 {win.total_lines} 行 · "
            f"显示 {win.first_line}-{win.last_line} · 匹配 {occ} 处 / {lines_hit} 行"
            + ("  ⚠ 文件过大，仅读取开头" if win.truncated else "")
        )
        p.insert("end", head + "\n", "head")
        if win.error:
            p.insert("end", f"\n  ⚠ {win.error}\n", "warn")
            p.configure(state="disabled")
            p.see("1.0")
            return
        if win.first_line > 1:
            p.insert("end", f"  ⋯ 上方省略 {win.first_line - 1} 行\n", "sep")

        pattern = self._pattern
        center = win.center_line
        for no, text in win.lines:
            tk_line = int(p.index("end-1c").split(".")[0])
            self._preview_lines.append((tk_line, no))
            is_center = no == center
            p.insert("end", f"{no:>6}  ", "lineno")
            if is_center and pattern is not None:
                pos = 0
                try:
                    matches = [(m.start(), m.end()) for m in pattern.finditer(text)]
                except Exception:
                    matches = []
                for start, end in matches:
                    start, end = max(0, start), min(len(text), end)
                    if start > pos:
                        p.insert("end", text[pos:start], "hitline")
                    p.insert("end", text[start:end] or "∅", ("hitline", "mark"))
                    pos = end
                if pos < len(text):
                    p.insert("end", text[pos:], "hitline")
            else:
                p.insert("end", text, "ctx")
            p.insert("end", "\n")
            p.tag_add("hitline" if is_center else "row", f"{tk_line}.0", f"{tk_line}.end+1c")
        if win.last_line < win.total_lines:
            p.insert("end", f"  ⋯ 下方省略 {win.total_lines - win.last_line} 行\n", "sep")
        p.configure(state="disabled")
        try:
            p.see(f"{self._preview_lines[0][0]}.0" if self._preview_lines else "1.0")
        except tk.TclError:
            pass

    def _set_preview_text(self, text: str) -> None:
        p = self.preview
        p.configure(state="normal")
        p.delete("1.0", "end")
        if text:
            p.insert("1.0", text, "ctx")
        p.configure(state="disabled")
        self._preview_lines = []

    def _preview_line_at(self, y: int) -> Optional[int]:
        """把预览区鼠标 y 坐标换算成文件行号。"""
        if not self._preview_lines:
            return self._current_line
        try:
            tk_line = int(self.preview.index(f"@0,{y}").split(".")[0])
        except tk.TclError:
            return self._current_line
        best = None
        for line, file_line in self._preview_lines:
            if line <= tk_line:
                best = file_line
            else:
                break
        if best is None:
            best = self._preview_lines[0][1]
        if best != self._current_line:
            self._current_line = best
            iid = f"h{best}"
            if self.hit_tree.exists(iid):
                self.hit_tree.selection_set(iid)
                self.hit_tree.see(iid)
        return best

    # ------------------------------------------------------------------ #
    # 右键菜单 (R5)
    # ------------------------------------------------------------------ #
    def _popup_menu(self, event, widget, kind: str) -> str:
        path: Optional[str] = None
        line: Optional[int] = None
        if kind == "file":
            iid = widget.identify_row(event.y)
            if iid and iid in self._rows:
                widget.selection_set(iid)
                path = self._rows[iid]
                hit = self._hits.get(path)
                if hit and hit.hits:
                    line = hit.hits[0].line_no
                if self._current_file != path:
                    self.show_file(path)
            elif not self._current_file:
                return "break"
        elif kind == "hit":
            iid = widget.identify_row(event.y)
            if iid and iid.startswith("h") and iid != "hmore":
                try:
                    line = int(iid[1:])
                except ValueError:
                    line = None
            path = self._current_file
            if line:
                self._current_line = line
                self.show_preview(path, line)
        else:  # preview
            path = self._current_file
            line = self._preview_line_at(event.y)

        if not path:
            return "break"
        hit = self._hits.get(path)
        self._menu_ctx = M.MenuContext(
            path=path,
            line=line,
            display=os.path.basename(path),
            occurrences=hit.occurrences if hit else None,
            encoding=hit.encoding if hit else "",
        )
        try:
            self.ctx_menu.tk_popup(event.x_root, event.y_root)
        finally:
            self.ctx_menu.grab_release()
        return "break"

    def _fill_ctx_menu(self) -> None:
        menu = self.ctx_menu
        menu.delete(0, "end")
        if not self._menu_ctx.path:
            menu.add_command(label="（没有可操作的文件）", state="disabled")
            return
        plan = M.build_menu_plan(self._menu_ctx, self._apps, last_app=self.config.get("last_app", ""))
        M.attach_plan(menu, plan, self._act)

    def _act(self, action: str, payload) -> None:
        ctx = self._menu_ctx
        path = ctx.path or self._current_file
        if not path and action not in (M.ACTION_ADD_APP,):
            self._update_status("没有选中文件", warn=True)
            return
        try:
            if action == M.ACTION_OPEN_SPEC and isinstance(payload, AppSpec):
                self._open_with(payload, ctx.line)
            elif action == M.ACTION_OPEN_DEFAULT:
                res = launch_default(path)
                self._report_launch(res, "默认程序", path)
            elif action == M.ACTION_OPEN_AS:
                res = launch_open_as_dialog(path)
                if not res.ok:
                    self._update_status(res.error or "无法打开系统对话框", error=True)
            elif action == M.ACTION_LOCATE:
                self._locate_line(path, ctx.line)
            elif action == M.ACTION_REVEAL:
                launch_reveal(path)
            elif action == M.ACTION_TERMINAL:
                launch_terminal(os.path.dirname(path))
            elif action == M.ACTION_COPY_PATH:
                self._copy(path, "文件路径")
            elif action == M.ACTION_COPY_NAME:
                self._copy(os.path.basename(path), "文件名")
            elif action == M.ACTION_COPY_LINE:
                self._copy_line(path, ctx.line)
            elif action == M.ACTION_COPY_ALL:
                self._copy_all(path)
            elif action == M.ACTION_ADD_APP:
                self._add_custom_app()
            elif action == M.ACTION_REMOVE_APP:
                if self.config.remove_user_app(str(payload)):
                    self._save_config()
                    self._load_apps(async_run=True)
                    self._update_status(f"已移除自定义应用：{payload}")
            else:
                self._update_status(f"未知动作：{action}", warn=True)
        except OSError as exc:
            self._update_status(f"操作失败：{exc}", error=True)

    def _open_with(self, spec: AppSpec, line: Optional[int]) -> None:
        target_line = line if spec.supports_line() else None
        res = launch(spec, self._menu_ctx.path or self._current_file or "", target_line)
        if res.ok:
            self.config.set("last_app", spec.name)
            self._save_config()
        self._report_launch(res, spec.name, self._menu_ctx.path or self._current_file or "")

    def _report_launch(self, res, name: str, path: str) -> None:
        if res.ok and not res.fallback:
            self._update_status(f"已用 {name} 打开 {os.path.basename(path)}")
        elif res.fallback:
            self._update_status(f"{name} 启动失败（{res.error}），已改用默认程序", warn=True)
        else:
            self._update_status(res.error or "打开失败", error=True)

    def _open_current_with_last_app(self) -> None:
        path = self._current_file
        if not path:
            return
        last = self.config.get("last_app", "")
        spec = next((a for a in self._apps if a.name == last), None)
        if spec is None:
            spec = next((a for a in self._apps if a.group in ("user", "editor")), None)
        if spec is None:
            self._report_launch(launch_default(path), "默认程序", path)
            return
        self._menu_ctx = M.MenuContext(
            path=path,
            line=self._current_line,
            display=os.path.basename(path),
            occurrences=self._hits[path].occurrences if path in self._hits else None,
        )
        self._open_with(spec, self._current_line)

    def _locate_line(self, path: str, line: Optional[int]) -> None:
        if not line:
            self._update_status("无法确定行号", warn=True)
            return
        spec = next(
            (a for a in self._apps if a.supports_line() and a.name == self.config.get("last_app", "")),
            None,
        ) or next((a for a in self._apps if a.supports_line()), None)
        if spec is None:
            self._update_status("没有支持定位到行的编辑器（可添加自定义应用并设置行参数）", warn=True)
            return
        self._menu_ctx = M.MenuContext(path=path, line=line, display=os.path.basename(path))
        self._open_with(spec, line)

    # ------------------------------------------------------------------ #
    # 应用发现 / 自定义应用
    # ------------------------------------------------------------------ #
    def _load_apps(self, async_run: bool = False) -> None:
        user_specs = [spec_from_dict(d) for d in self.config.user_apps()]

        def work() -> None:
            try:
                apps = detect_apps(user_apps=user_specs)
            except OSError:
                apps = list(user_specs)
            if not self._closing:
                self._queue.put(("apps", apps))

        if async_run:
            threading.Thread(target=work, name="strfind-apps", daemon=True).start()
        else:
            work()

    def _set_app_hint(self, count: int) -> None:
        """把"发现 N 个可用打开方式"写在右侧提示区，不占用状态栏（状态栏留给搜索）。"""
        if getattr(self, "_config_note", None):
            return  # 配置写入问题更重要，别被应用数量提示覆盖掉
        base = str(getattr(self, "_base_hint", "") or self.hint_label.cget("text"))
        self._base_hint = base.split("   ·  ")[0]
        self.hint_label.configure(
            text=self._base_hint + "   ·  已发现 " + str(count) + " 个可用打开方式"
        )

    def _add_custom_app(self) -> None:
        path = filedialog.askopenfilename(
            title="选择用来打开文件的应用",
            filetypes=[("应用程序", "*.exe"), ("所有文件", "*.*")],
        )
        if not path:
            return
        name = os.path.splitext(os.path.basename(path))[0]
        added = self.config.add_user_app({"name": name, "path": path, "group": "user"})
        self._save_config()
        self._load_apps(async_run=True)
        self._update_status(
            f"已添加自定义应用：{name}" if added else f"自定义应用已存在：{name}"
        )

    # ------------------------------------------------------------------ #
    # 杂项
    # ------------------------------------------------------------------ #
    def browse_directory(self) -> None:
        initial = self.root_var.get().strip() or os.getcwd()
        chosen = filedialog.askdirectory(title="选择搜索目录",
                                        initialdir=initial if os.path.isdir(initial) else None)
        if chosen:
            self.root_var.set(os.path.normpath(chosen))
            self.config.add_recent("recent_dirs", self.root_var.get())
            self._save_config()
            self.query_entry.focus_set()

    def _fill_recent_menu(self) -> None:
        for menu in (self.recent_menu, getattr(self, "dir_history_menu", None)):
            if menu is None:
                continue
            menu.delete(0, "end")
            dirs = [d for d in self.config.get("recent_dirs", []) if isinstance(d, str)]
            if not dirs:
                menu.add_command(label="（暂无历史目录）", state="disabled")
                continue
            for d in dirs[:10]:
                menu.add_command(label=d, command=lambda value=d: self._pick_dir(value))
            menu.add_separator()
            menu.add_command(label="清空历史", command=self._clear_dirs)

    def _pick_dir(self, value: str) -> None:
        self.root_var.set(value)
        self.start_search()

    def _clear_dirs(self) -> None:
        self.config.set("recent_dirs", [])
        self._save_config()

    def _copy(self, text: str, what: str = "内容") -> None:
        if not text:
            return
        self.root.clipboard_clear()
        self.root.clipboard_append(text)
        self._update_status(f"已复制{what}（{len(text)} 字符）")

    def _copy_selection(self) -> str:
        try:
            sel = self.preview.get("sel.first", "sel.last")
        except tk.TclError:
            return "break"
        self._copy(sel, "选中内容")
        return "break"

    def _copy_line(self, path: str, line: Optional[int]) -> None:
        if not line:
            self._update_status("没有可复制的行", warn=True)
            return
        try:
            lines, _enc, _ = self._cache.lines(path)
        except OSError as exc:
            self._update_status(f"读取失败：{exc}", error=True)
            return
        if 1 <= line <= len(lines):
            self._copy(lines[line - 1], f"第 {line} 行")
        else:
            self._update_status("行号超出范围", warn=True)

    def _copy_all(self, path: str) -> None:
        hit = self._hits.get(path)
        if hit is None:
            return
        lines = [f"# {path}  匹配 {hit.occurrences} 处 / {hit.hit_lines} 行  [{hit.encoding}]"]
        lines += [f"{h.line_no}: (×{h.count}) {h.excerpt}" for h in hit.hits]
        self._copy("\n".join(lines), "该文件全部匹配结果")

    def _save_config(self) -> None:
        """保存配置并在需要时提示用户。Config.save() 自身不抛异常，界面绝不会被它打断。"""
        self.config.save()
        self._note_config()

    def _note_config(self) -> None:
        """告知"配置存到备用位置了"或"配置根本存不下"，同一个提示只说一次。"""
        note = self.config.fallback_note or self.config.save_error
        if not note or note == getattr(self, "_config_note", None):
            return
        self._config_note = note
        self.hint_label.configure(text=note)
        if not self._running:
            self._update_status(note, warn=True)

    def _persist(self, opts: SearchOptions) -> None:
        self.config.add_recent("recent_dirs", self.root_var.get().strip())
        self.config.add_recent("recent_queries", opts.query, limit=15)
        self.config.update_options(
            case_sensitive=opts.case_sensitive,
            whole_word=opts.whole_word,
            use_regex=opts.use_regex,
            context_before=opts.context_before,
            context_after=opts.context_after,
            include=self.include_var.get().strip(),
            exclude=self.exclude_var.get().strip(),
            recursive=opts.recursive,
            skip_binary=opts.skip_binary,
            max_file_mb=opts.max_file_mb,
        )
        self._save_config()

    def _update_status(self, text: Optional[str] = None, error: bool = False, warn: bool = False) -> None:
        if text is not None:
            self.status_var.set(text)
            self.status_label.configure(style="StatusWarn.TLabel" if error else "Status.TLabel")
            return
        stats = self._stats
        if self._running and stats is not None:
            self.status_var.set(
                f"扫描中… {stats.files_scanned} 个文件 · {stats.files_matched} 个匹配 · "
                f"{stats.occurrences} 处 · {stats.bytes_read / 1048576:.1f} MB · {stats.elapsed_s:.1f}s"
                + (f" · 警告 {len(stats.errors)}" if stats.errors else "")
            )
        elif self._running:
            self.status_var.set("准备中…")
        elif stats is not None and not error and not warn:
            self.status_var.set(
                f"完成：{stats.files_matched} 个文件匹配 · {stats.occurrences} 处 · {stats.matched_lines} 行 · "
                f"扫描 {stats.files_scanned} 个文件 · {stats.elapsed_s:.2f}s"
                + (f" · 跳过 {stats.skipped}" if stats.skipped else "")
                + (f" · 警告 {len(stats.errors)}" if stats.errors else "")
                + (" · 已停止" if stats.cancelled else "")
            )

    # ------------------------------------------------------------------ #
    # 关于 / 帮助
    # ------------------------------------------------------------------ #
    def _show_about(self) -> tk.Toplevel:
        """关于对话框：版本 + 简介 + 隐私说明（纯文字，无打赏/收款码）。"""
        from .. import __version__

        if getattr(self, "_about_win", None) and self._about_win.winfo_exists():
            self._about_win.lift()
            self._about_win.focus_set()
            return self._about_win

        win = tk.Toplevel(self.root)
        self._about_win = win
        win.title("关于 StrFind")
        win.configure(bg=COLORS["panel"], padx=18, pady=16)
        win.resizable(False, False)
        try:
            win.transient(self.root)
            win.grab_set()
        except tk.TclError:  # 无交互桌面时不影响内容渲染
            pass

        ttk.Label(win, text=f"StrFind {__version__}", style="TLabel").pack(anchor="w")
        intro = (
            "指定目录搜索字符串，显示每个文件的匹配数量，\n"
            "预览匹配处上下 N 行，并可右键选择用哪个软件\n"
            "打开命中文件（支持定位到行）。\n\n"
            "纯 Python + Tkinter，无第三方依赖。"
        )
        ttk.Label(win, text=intro, style="TLabel", justify="left").pack(anchor="w", pady=(6, 0))

        note = "只在你选择的目录中读取文件，不联网、不上传任何内容。"
        ttk.Label(win, text=note, style="Muted.TLabel", wraplength=330,
                  justify="left").pack(anchor="w", pady=(12, 0))
        buttons = ttk.Frame(win)
        buttons.pack(anchor="e", pady=(14, 0))
        ttk.Button(buttons, text="关闭", width=8, command=win.destroy).pack(side="right")

        win.bind("<Escape>", lambda _e: win.destroy())
        win.bind("<Return>", lambda _e: win.destroy())
        try:
            win.update_idletasks()
            px, py = self.root.winfo_rootx(), self.root.winfo_rooty()
            pw, _ph = self.root.winfo_width(), self.root.winfo_height()
            w, h = win.winfo_width(), win.winfo_height()
            win.geometry(f"+{px + max(0, (pw - w) // 2)}+{max(0, py - 20)}")
        except tk.TclError:
            pass
        win.focus_set()
        return win

    def _show_help(self) -> None:
        messagebox.showinfo(
            "使用说明",
            "1) 选择目录 → 输入字符串 → 搜索（F5）\n"
            "2) 左表：每个文件的匹配数 / 命中行数（点表头排序）\n"
            "3) 左表选文件 → 右上匹配列表 → 右下显示该处上下 N 行\n"
            "4) 右键命中文件：打开方式 ▸ / 选择其他应用… / 复制路径 / 资源管理器中显示\n"
            "5) 双击条目：用上次使用的应用打开；Ctrl+Enter：打开并定位到行\n"
            "6) 命令行：python -m strfind --cli --root DIR --query STR --json",
        )

    def on_close(self) -> None:
        self._closing = True
        self._cancel.set()
        try:
            self.config.set_window(
                width=self.root.winfo_width(),
                height=self.root.winfo_height(),
                x=self.root.winfo_x(),
                y=self.root.winfo_y(),
                maximized=(self.root.state() == "zoomed"),
            )
            self._save_config()
        except (OSError, tk.TclError):
            pass
        self.root.destroy()


def run_gui(root: Optional[str] = None, query: Optional[str] = None) -> int:
    """启动 GUI；无显示环境时给出 CLI 提示并返回非 0。"""
    cfg = Config().load()
    try:
        tk_root = tk.Tk()
    except tk.TclError as exc:
        print(
            f"无法创建图形界面（{exc}）。\n"
            "可用命令行模式代替：python -m strfind --cli --root DIR --query STR",
            file=sys.stderr,
        )
        return 3
    app = MainWindow(tk_root, cfg, initial_root=root, initial_query=query)
    tk_root.mainloop()
    return 0

"""界面外观：颜色、字体、少量 ttk 样式（集中在一处，便于换肤）。"""

from __future__ import annotations

import tkinter as tk
from tkinter import font as tkfont

__all__ = ["COLORS", "FONTS", "apply_style", "make_fonts"]

#: 配色（浅色主题，匹配 Windows 原生观感）
COLORS = {
    "bg": "#f4f5f7",
    "panel": "#ffffff",
    "border": "#d6d9de",
    "text": "#1f2328",
    "muted": "#6b7280",
    "accent": "#1a7f37",
    "accent_bg": "#e6f4ea",
    "danger": "#b42318",
    "warn": "#8a5a00",
    # 预览区
    "code_bg": "#fbfbfd",
    "code_lineno": "#9aa0a6",
    "code_ctx": "#24292f",
    "code_hitline": "#f3f7ed",
    "code_match": "#ffe08a",
    "code_sep": "#c3c8cf",
    "code_head_bg": "#eceff3",
    # 列表
    "tree_sel": "#cfe3f7",
    "tree_alt": "#f8f9fb",
}

FONTS = {"ui": 10, "mono": 11}


def make_fonts(root: tk.Misc) -> dict[str, tkfont.Font]:
    """尽量用雅黑 + Cascadia/Consolas，缺失时回退 Tk 默认字体。"""

    def pick(candidates: list[str], size: int, family_default: str, **kw) -> tkfont.Font:
        families = set(tkfont.families(root))
        for fam in candidates:
            if fam in families:
                return tkfont.Font(root=root, family=fam, size=size, **kw)
        return tkfont.Font(root=root, family=family_default, size=size, **kw)

    return {
        "ui": pick(["Microsoft YaHei UI", "Microsoft YaHei", "Segoe UI"], FONTS["ui"], "TkDefaultFont"),
        "ui_small": pick(["Microsoft YaHei UI", "Microsoft YaHei", "Segoe UI"], 9, "TkDefaultFont"),
        "mono": pick(["Cascadia Mono", "Cascadia Code", "Consolas", "Menlo"], FONTS["mono"], "TkFixedFont"),
        "mono_small": pick(["Cascadia Mono", "Consolas"], 9, "TkFixedFont"),
        "bold": pick(["Microsoft YaHei UI", "Microsoft YaHei", "Segoe UI"], FONTS["ui"], "TkDefaultFont", weight="bold"),
    }


def apply_style(root: tk.Misc, fonts: dict[str, tkfont.Font]) -> None:
    from tkinter import ttk

    style = ttk.Style(root)
    for name in ("vista", "windows", "clam"):
        try:
            style.theme_use(name)
            if style.theme_use() == name:
                break
        except tk.TclError:
            continue
    root.configure(bg=COLORS["bg"])
    style.configure(".", background=COLORS["bg"], foreground=COLORS["text"], font=fonts["ui"])
    style.configure("TLabel", background=COLORS["bg"], foreground=COLORS["text"])
    style.configure("Muted.TLabel", background=COLORS["bg"], foreground=COLORS["muted"], font=fonts["ui_small"])
    style.configure("Status.TLabel", background=COLORS["bg"], foreground=COLORS["text"], padding=(8, 3))
    style.configure("StatusWarn.TLabel", background=COLORS["bg"], foreground=COLORS["danger"], padding=(8, 3))
    style.configure("TEntry", padding=3)
    style.configure("TButton", padding=(9, 3))
    style.configure("Accent.TButton", padding=(9, 3))
    style.configure("Treeview", rowheight=22, font=fonts["ui"], background=COLORS["panel"], fieldbackground=COLORS["panel"])
    style.configure("Treeview.Heading", font=fonts["ui"], padding=(6, 4))
    style.map(
        "Treeview",
        background=[("selected", COLORS["tree_sel"])],
        foreground=[("selected", COLORS["text"])],
    )
    style.configure("TNotebook.Tab", padding=(12, 4))
    style.configure("TLabelframe", background=COLORS["bg"])
    style.configure("TLabelframe.Label", background=COLORS["bg"], foreground=COLORS["muted"])

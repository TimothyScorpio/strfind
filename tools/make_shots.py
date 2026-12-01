# -*- coding: utf-8 -*-
"""开发辅助：用真实 Tk 窗口生成两张截图（主界面 + 右键"打开方式"）。

用法：python tools/make_shots.py
"""
from __future__ import annotations

import json
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, ROOT)

import tkinter as tk  # noqa: E402

from strfind.config import Config  # noqa: E402
from strfind.ui import menu as M  # noqa: E402
from strfind.ui.main_window import MainWindow  # noqa: E402

DOCS = os.path.join(ROOT, "docs")
os.makedirs(DOCS, exist_ok=True)
CFG = os.path.join(ROOT, ".shots-cfg.json")


def pump(root, seconds=0.3, until=None):
    deadline = time.time() + seconds
    while time.time() < deadline:
        root.update()
        if until is not None and until():
            return True
        time.sleep(0.01)
    return bool(until is not None and until())


def grab(root, path, pad_top=0, pad_right=0):
    from PIL import ImageGrab

    x, y = root.winfo_rootx(), root.winfo_rooty()
    w, h = root.winfo_width(), root.winfo_height()
    box = (max(0, x), max(0, y - pad_top), x + w + pad_right, y + h)
    ImageGrab.grab(bbox=box, all_screens=True).save(path)
    return {"bbox": list(box)}


def main():
    if os.path.exists(CFG):
        os.remove(CFG)
    root = tk.Tk()
    app = MainWindow(root, Config(CFG).load())
    app.root.geometry("1420x880+70+40")
    app.root_var.set(os.path.join(ROOT, "tests"))
    app.query_var.set("fixtures")
    app.start_search()
    pump(root, 25.0, lambda: not app._running)
    pump(root, 0.4)

    target = os.path.join(ROOT, "tests", "test_engine.py")
    iid = app._path_iid.get(target)
    if iid:
        app.file_tree.selection_set(iid)
        app.file_tree.see(iid)
        root.update()
        hits = app.hit_tree.get_children()
        if len(hits) > 4:
            app.hit_tree.selection_set(hits[4])
            app.hit_tree.see(hits[4])
            root.update()

    app.root.deiconify()
    app.root.attributes("-topmost", True)
    pump(root, 0.4)
    info = {"shot1": grab(root, os.path.join(DOCS, "screenshot.png"))}

    # 第二张：右键"打开方式"菜单展开
    app._menu_ctx = M.MenuContext(
        path=target, line=app._current_line or 1, display=os.path.basename(target),
        occurrences=app._hits[target].occurrences if target in app._hits else None,
    )
    app._fill_ctx_menu()
    x = app.root.winfo_rootx() + 300
    y = app.root.winfo_rooty() + 130
    app.root.attributes("-topmost", False)   # 否则弹层菜单会被主窗口压在下面
    app.root.lift()
    app.ctx_menu.post(x, y)
    pump(root, 1.2)
    info["menu_mapped"] = app.ctx_menu.winfo_ismapped()
    if info["menu_mapped"]:
        info["shot2"] = grab(root, os.path.join(DOCS, "screenshot-open-with.png"))
    else:  # 无人值守会话里 Tk 弹出菜单不会映射，别拿重复图冒充
        info["shot2"] = "跳过：菜单未映射（无交互桌面），菜单内容改由测试断言"
    app.ctx_menu.unpost()
    pump(root, 0.3)
    app.root.attributes("-topmost", False)

    info["status"] = app.status_var.get()
    info["hint"] = str(app.hint_label.cget("text"))
    info["apps"] = len(app._apps)
    root.destroy()
    if os.path.exists(CFG):
        os.remove(CFG)
    print(json.dumps(info, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()

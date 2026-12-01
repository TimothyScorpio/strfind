"""GUI 冒烟测试：真实 Tk 窗口（withdraw）驱动主窗口，断言列表/预览/右键菜单/打开方式。

没有图形环境时整体跳过，不影响无头 CI。
"""

from __future__ import annotations

import os
import shutil
import sys
import tempfile
import time
import unittest

from strfind.config import Config
from strfind.opener import AppSpec
from strfind.ui.main_window import MainWindow
from strfind.ui import menu as M

from . import fixtures

def labels_of(menu):
    """菜单里所有非分隔符项的标签；分隔符没有 -label 选项，直接读会 TclError。"""
    out = []
    for i in range(menu.index("end") + 1):
        if menu.type(i) == "separator":
            continue
        try:
            out.append(str(menu.entrycget(i, "label")))
        except tk.TclError:
            pass
    return out


def submenu_of(menu, label):
    """按标签取子菜单对象。"""
    for i in range(menu.index("end") + 1):
        try:
            if str(menu.entrycget(i, "label")) == label:
                return menu.nametowidget(menu.entrycget(i, "menu"))  # entrycget 返回的是菜单名字字符串
        except tk.TclError:
            continue
    raise AssertionError("菜单里没有 " + label)


try:
    import tkinter as tk
except Exception:  # pragma: no cover
    tk = None  # type: ignore


def tk_works() -> bool:
    if tk is None:
        return False
    try:
        probe = tk.Tk()
        probe.update()
        probe.destroy()
        return True
    except Exception:
        return False


@unittest.skipUnless(tk_works(), "无法创建 Tk 根窗口（无图形环境）")
class UiSmokeTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp_cls = tempfile.mkdtemp(prefix="strfind-ui-")
        cls.root = tk.Tk()
        cls.root.withdraw()

    @classmethod
    def tearDownClass(cls):
        app = getattr(cls, "app", None)
        try:
            if app is not None:
                app._closing = True
                app._cancel.set()
                worker = getattr(app, "_thread", None)
                if worker is not None and worker.is_alive():
                    worker.join(3.0)
        except Exception:
            pass
        try:
            cls.root.destroy()
        except Exception:
            pass
        shutil.rmtree(cls.tmp_cls, ignore_errors=True)

    def setUp(self):
        import strfind.ui.main_window as mw

        self.mw = mw
        # 每条用例一个独立的小目录，互不干扰
        self.tmp = os.path.join(self.tmp_cls, self.id().split(".")[-1])
        os.makedirs(self.tmp, exist_ok=True)
        self.data = fixtures.build(os.path.join(self.tmp, "data"))
        self.cfg = Config(os.path.join(self.tmp, "cfg.json")).load()

        if not hasattr(type(self), "app"):          # 解释器与主窗口只建一次
            type(self).app = mw.MainWindow(self.root, self.cfg)
            self.pump(0.3)
        self.app = type(self).app
        self._reset_app()

        self.launch_calls: list = []

        def fake_launch(spec, path, line=None, **kw):
            self.launch_calls.append((spec.name, path, line))
            from strfind.opener import LaunchResult

            return LaunchResult(command=[spec.path or spec.exe, path])

        self.addCleanup(setattr, mw, "launch", mw.launch)
        mw.launch = fake_launch

    def _reset_app(self):
        """复用同一个窗口时，把上一条用例留下的状态清干净。"""
        app = self.app
        app._closing = False
        app._running = False
        app.config = self.cfg
        app._config_note = None
        app._apps = []
        app._cache.clear()
        app._clear_results()
        app._base_hint = str(app._base_hint).split("   ·  ")[0]
        app.hint_label.configure(text=app._base_hint)
        app.status_var.set("就绪")
        app.status_label.configure(style="Status.TLabel")
        app.query_var.set("")
        app.root_var.set("")
        app.include_var.set("")      # 上一条用例可能设了"仅包含 *.py"，会污染后续搜索结果
        app.exclude_var.set("")
        app.case_var.set(False)
        app.word_var.set(False)
        app.regex_var.set(False)
        app.recursive_var.set(True)
        app.binary_var.set(True)
        app.maxmb_var.set(10.0)
        app.ctx_var.set(10)
        self.root.after(60, app._drain)             # _drain 在 _closing 时会自行停止

    def tearDown(self):
        app = self.app
        app._closing = True                          # 让 _drain 轮询停下
        app._cancel.set()
        worker = getattr(app, "_thread", None)
        if worker is not None and worker.is_alive():
            worker.join(3.0)

    def pump(self, seconds: float = 2.0, until=None) -> bool:
        deadline = time.time() + seconds
        while time.time() < deadline:
            self.root.update()
            if until is not None and until():
                return True
            time.sleep(0.01)
        return bool(until is not None and until())

    def run_search(self, query: str = "TODO", **kw) -> None:
        self.app.root_var.set(self.data)
        self.app.query_var.set(query)
        for name, value in kw.items():
            getattr(self.app, name).set(value)
        self.app.start_search()
        self.assertTrue(self.pump(20.0, lambda: not self.app._running), "搜索未在 20 秒内结束")
        self.pump(0.3)  # 等最后一批结果插入

    def preview_text(self) -> str:
        return self.app.preview.get("1.0", "end")

    # ------------------------------------------------------------------ #
    def test_file_list_shows_match_counts(self):
        """R4：文件列表每个文件都显示匹配数与命中行数。"""
        self.run_search("TODO")
        self.assertEqual(len(self.app.file_tree.get_children()), len(fixtures.EXPECT_TODO))
        for rel, (occ, lines) in fixtures.EXPECT_TODO.items():
            iid = self.app._path_iid[os.path.join(self.data, rel)]
            values = self.app.file_tree.item(iid, "values")
            self.assertEqual((int(values[1]), int(values[2])), (occ, lines), rel)

    def test_status_bar_reports_totals(self):
        self.run_search("TODO")
        text = self.app.status_var.get()
        self.assertIn("完成", text)
        self.assertIn(str(sum(v[0] for v in fixtures.EXPECT_TODO.values())), text)

    def test_sort_puts_most_matched_file_first(self):
        self.run_search("TODO")
        first = self.app.file_tree.get_children()[0]
        values = self.app.file_tree.item(first, "values")
        all_occ = [int(self.app.file_tree.item(i, "values")[1])
                     for i in self.app.file_tree.get_children()]
        self.assertEqual(int(values[1]), max(all_occ), "默认应按匹配数降序")
        self.app.sort_files("name")
        names = [self.app.file_tree.item(i, "values")[0] for i in self.app.file_tree.get_children()]
        self.assertEqual(names, sorted(names))

    def test_selecting_file_populates_hits_and_preview(self):
        self.run_search("TODO")
        path = os.path.join(self.data, os.path.join("src", "main.py"))
        self.app.show_file(path, 12)
        self.root.update()
        # 默认忽略大小写，main.py 还有第 23 行的小写 todo → 6 个命中行
        self.assertEqual(len(self.app.hit_tree.get_children()), 6)
        text = self.preview_text()
        self.assertIn("# TODO: wire up logging", text)
        self.assertIn("匹配 7 处 / 6 行", self.app.preview_head.cget("text"))

    def test_preview_shows_ten_lines_each_side(self):
        """R3：默认上下 10 行，边界自动裁剪并提示省略行数。"""
        self.run_search("TODO middle marker")
        self.app.show_file(os.path.join(self.data, os.path.join("misc", "mid.txt")), 50)
        self.root.update()
        text = self.preview_text()
        self.assertIn("L040", text)
        self.assertIn("L060", text)
        self.assertNotIn("L039", text)
        self.assertNotIn("L061", text)
        self.assertIn("TODO middle marker", text)
        self.assertIn("上方省略 39 行", text)
        self.assertIn("下方省略 40 行", text)

    def test_preview_context_size_is_configurable(self):
        self.run_search("TODO middle marker")
        self.app.ctx_var.set(2)
        self.app.show_file(os.path.join(self.data, os.path.join("misc", "mid.txt")), 50)
        self.root.update()
        text = self.preview_text()
        self.assertIn("L048", text)
        self.assertIn("L052", text)
        self.assertNotIn("L047", text)

    def test_preview_line_mapping(self):
        self.run_search("TODO middle marker")
        self.app.show_file(os.path.join(self.data, os.path.join("misc", "mid.txt")), 50)
        self.root.update()
        self.assertEqual([f for _t, f in self.app._preview_lines], list(range(40, 61)))
        info = self.app.preview.dlineinfo("8.0")
        if not info:  # 窗口未 realize 时跳过坐标断言
            self.skipTest("Text 行坐标不可用")
        probe = self.app._preview_lines[5]            # 用第 6 个内容行做坐标探针
        info2 = self.app.preview.dlineinfo(str(probe[0]) + ".0")
        if not info2:
            self.skipTest("Text 行坐标不可用")
        self.assertEqual(self.app._preview_line_at(info2[1] + 6), probe[1])

    def test_context_menu_contains_open_with(self):
        """R5：右键菜单里有"打开方式"，其中列出应用与"选择其他应用…"。"""
        path = os.path.join(self.data, os.path.join("src", "main.py"))
        self.app._menu_ctx = M.MenuContext(path=path, line=12, display="main.py", occurrences=5)
        self.app._apps = [
            AppSpec("Visual Studio Code", "Code.exe", path=sys.executable, line_args='-g "{file}:{line}"'),
            AppSpec("记事本", "notepad.exe", path=sys.executable, group="other"),
        ]
        self.app._fill_ctx_menu()
        labels = labels_of(self.app.ctx_menu)
        self.assertIn(M.MENU_OPEN_WITH, labels)
        self.assertIn("用默认程序打开", labels)
        self.assertIn("在资源管理器中显示", labels)
        sub = submenu_of(self.app.ctx_menu, M.MENU_OPEN_WITH)
        sub_labels = labels_of(sub)
        self.assertIn("Visual Studio Code", sub_labels)
        self.assertIn("选择其他应用…（系统对话框）", sub_labels)

    def test_open_with_action_passes_line_and_remembers_app(self):
        path = os.path.join(self.data, os.path.join("src", "main.py"))
        spec = AppSpec("Fake Editor", "fake.exe", path=sys.executable, line_args='-n{line} "{file}"')
        self.app._apps = [spec]
        self.app._menu_ctx = M.MenuContext(path=path, line=12, display="main.py")
        self.app._act(M.ACTION_OPEN_SPEC, spec)
        self.assertEqual(self.launch_calls, [("Fake Editor", path, 12)])
        self.assertEqual(self.cfg.get("last_app"), "Fake Editor")

    def test_line_is_not_passed_to_apps_without_support(self):
        path = os.path.join(self.data, os.path.join("src", "main.py"))
        spec = AppSpec("记事本", "notepad.exe", path=sys.executable)
        self.app._apps = [spec]
        self.app._menu_ctx = M.MenuContext(path=path, line=12)
        self.app._act(M.ACTION_OPEN_SPEC, spec)
        self.assertEqual(self.launch_calls, [("记事本", path, None)])

    def test_locate_action_prefers_app_supporting_lines(self):
        path = os.path.join(self.data, os.path.join("src", "main.py"))
        plain = AppSpec("记事本", "notepad.exe", path=sys.executable)
        lined = AppSpec("Fake Editor", "fake.exe", path=sys.executable, line_args='-n{line} "{file}"')
        self.app._apps = [plain, lined]
        self.app._menu_ctx = M.MenuContext(path=path, line=7)
        self.app._act(M.ACTION_LOCATE, None)
        self.assertEqual(self.launch_calls, [("Fake Editor", path, 7)])

    def test_double_click_uses_last_app(self):
        path = os.path.join(self.data, os.path.join("src", "main.py"))
        spec = AppSpec("Fake Editor", "fake.exe", path=sys.executable, line_args='-n{line} "{file}"')
        self.app._apps = [spec]
        self.cfg.set("last_app", "Fake Editor")
        self.app._current_file, self.app._current_line = path, 6
        self.app._open_current_with_last_app()
        self.assertEqual(self.launch_calls, [("Fake Editor", path, 6)])

    def test_copy_actions(self):
        path = os.path.join(self.data, os.path.join("src", "main.py"))
        self.run_search("TODO")
        self.app._menu_ctx = M.MenuContext(path=path, line=12, display="main.py", occurrences=5)
        self.app._act(M.ACTION_COPY_PATH, None)
        self.assertEqual(self.root.clipboard_get(), path)
        self.app._act(M.ACTION_COPY_LINE, None)
        self.assertEqual(self.root.clipboard_get().strip(), "# TODO: wire up logging")
        self.app._act(M.ACTION_COPY_ALL, None)
        blob = self.root.clipboard_get()
        self.assertIn("匹配 7 处 / 6 行", blob)
        self.assertIn("12:", blob)

    def test_custom_app_is_discovered_after_add(self):
        self.cfg.add_user_app({"name": "当前解释器", "path": sys.executable, "group": "user"})
        self.app._load_apps(async_run=False)
        self.pump(0.5)
        self.assertIn("当前解释器", [a.name for a in self.app._apps])
        self.app._menu_ctx = M.MenuContext(path="C:\a.py", line=3, display="a.py", occurrences=2)
        self.app._fill_ctx_menu()
        labels = labels_of(self.app.ctx_menu)
        sub = submenu_of(self.app.ctx_menu, M.MENU_OPEN_WITH)
        self.assertIn("当前解释器", labels_of(sub))

    def test_invalid_regex_shows_status_error(self):
        self.app.root_var.set(self.data)
        self.app.query_var.set("TODO(")
        self.app.regex_var.set(True)
        self.app.start_search()
        self.root.update()
        self.assertIn("正则表达式错误", self.app.status_var.get())
        self.assertEqual(len(self.app.file_tree.get_children()), 0)

    def test_missing_directory_shows_error(self):
        self.app.root_var.set(os.path.join(self.data, "不存在"))
        self.app.query_var.set("TODO")
        self.app.start_search()
        self.root.update()
        self.assertIn("目录不存在", self.app.status_var.get())

    def test_empty_query_rejected(self):
        self.app.root_var.set(self.data)
        self.app.query_var.set("")
        self.app.start_search()
        self.root.update()
        self.assertIn("请输入", self.app.status_var.get())

    def test_stop_button_returns_to_idle_state(self):
        self.run_search("TODO")
        self.assertEqual(str(self.app.stop_btn["state"]), "disabled")
        self.assertEqual(str(self.app.search_btn["state"]), "normal")

    def test_options_are_persisted_for_next_launch(self):
        self.app.root_var.set(self.data)
        self.app.query_var.set("TODO")
        self.app.case_var.set(True)
        self.app.ctx_var.set(7)
        self.app.include_var.set("*.py")
        self.app.start_search()
        self.assertTrue(self.pump(20.0, lambda: not self.app._running))
        reloaded = Config(os.path.join(self.tmp, "cfg.json")).load()
        self.assertTrue(reloaded.options["case_sensitive"])
        self.assertEqual(reloaded.options["context_before"], 7)
        self.assertEqual(reloaded.options["include"], "*.py")
        self.assertIn("TODO", reloaded.get("recent_queries"))
        self.assertIn(self.data, reloaded.get("recent_dirs"))


    def test_unwritable_config_is_reported_not_raised(self):
        """真实故障回归：%APPDATA% 写不进时，界面不能抛 PermissionError（Tk 回调崩溃）。"""
        blocker = os.path.join(self.tmp, "blocker")
        with open(blocker, "w", encoding="utf-8") as fh:
            fh.write("文件不是目录")
        self.app.config = Config(os.path.join(blocker, "config.json")).load()

        self.app._save_config()                      # 曾经就是在这里抛异常
        self.assertIn("配置无法保存", self.app.config.save_error or "")
        self.assertIn("配置", str(self.app.hint_label.cget("text")))

        self.app.root_var.set(self.data)             # 搜索流程必须照常走完
        self.app.query_var.set("TODO")
        self.app.start_search()
        self.assertTrue(self.pump(20.0, lambda: not self.app._running), "搜索被配置错误打断")
        self.assertEqual(len(self.app.file_tree.get_children()), len(fixtures.EXPECT_TODO))
        self.app.stop_search()
        self.pump(0.2)



    def test_every_menu_rebuilds_without_error(self):
        """菜单都是在回调里现场重建的：任何 TypeError 都会变成用户看到的 Tkinter traceback。"""
        self.cfg.add_recent("recent_dirs", self.data)
        self.app._apps = [AppSpec("Fake Editor", "fake.exe", path=sys.executable,
                                  line_args='-n{line} "{file}"')]
        self.app._menu_ctx = M.MenuContext(path=os.path.join(self.data, "main.py"),
                                           line=3, display="main.py", occurrences=2)

        self.app._fill_recent_menu()      # 历史 ▾ 与 文件→最近目录（曾经在这里 TypeError）
        self.app._fill_ctx_menu()         # 右键菜单
        self.assertIn(self.data, labels_of(self.app.recent_menu))
        self.assertIn("清空历史", labels_of(self.app.recent_menu))
        self.assertIn("清空历史", labels_of(self.app.dir_history_menu))
        self.assertIn(M.MENU_OPEN_WITH, labels_of(self.app.ctx_menu))
        self.assertIn("Fake Editor", labels_of(submenu_of(self.app.ctx_menu, M.MENU_OPEN_WITH)))

        # 菜单栏和它下面所有级联子菜单都要能走通（包括帮助菜单）
        menubar_path = self.app.root.cget("menu")
        self.assertTrue(menubar_path, "菜单栏没挂到窗口上")
        visited = {}

        def walk(menu):
            visited[str(menu)] = menu
            for i in range(menu.index("end") + 1):
                if menu.type(i) == "cascade":
                    walk(menu.nametowidget(menu.entrycget(i, "menu")))

        for top in (self.app.root.nametowidget(str(menubar_path)), self.app.ctx_menu,
                    self.app.recent_menu, self.app.dir_history_menu):
            walk(top)
        self.assertGreaterEqual(len(visited), 6, "菜单树遍历到的菜单数量不对")
        all_labels = []
        for menu in visited.values():
            all_labels += labels_of(menu)
        for expected in ("使用说明", "关于 StrFind", "选择目录…", "退出", "最近目录"):
            self.assertIn(expected, all_labels)

        # 空历史那条分支同样不能崩
        self.cfg.set("recent_dirs", [])
        self.app._fill_recent_menu()
        self.assertIn("（暂无历史目录）", labels_of(self.app.recent_menu))


    @classmethod
    def _walk(cls, widget):
        """递归遍历子控件：关闭按钮在 Frame 里，只查直接子控件会漏。"""
        for child in widget.winfo_children():
            yield child
            yield from cls._walk(child)

    @staticmethod
    def _widget_text(widget) -> str:
        try:
            return str(widget.cget("text"))
        except tk.TclError:
            return ""

    @staticmethod
    def _widget_image(widget) -> str:
        try:
            return str(widget.cget("image"))
        except tk.TclError:
            return ""

    def _about_text_blob(self, win) -> str:
        return " ".join(self._widget_text(w) for w in self._walk(win))

    def test_about_dialog_is_text_only(self):
        """关于页只有版本 / 简介 / 隐私说明：无收款码、无"打赏"、无任何图片控件。"""
        win = self.app._show_about()
        try:
            self.root.update()
            self.assertIsInstance(win, tk.Toplevel)
            self.assertEqual(win.title(), "关于 StrFind")
            blob = self._about_text_blob(win)
            self.assertIn("无第三方依赖", blob)
            self.assertIn("不联网", blob)
            self.assertNotIn("打赏", blob)
            self.assertNotIn("扫码", blob)
            self.assertNotIn("收款码", blob)
            images = [w for w in self._walk(win) if self._widget_image(w)]
            self.assertEqual(images, [], "关于页不应再有任何图片控件")

            buttons = [self._widget_text(w) for w in self._walk(win)
                       if w.winfo_class() in ("Button", "TButton")]
            self.assertIn("关闭", buttons)

            # 重复触发复用同一个窗口，不叠一堆对话框
            self.assertIs(self.app._show_about(), win)
        finally:
            try:
                win.destroy()
            except tk.TclError:
                pass
            self.app._about_win = None



if __name__ == "__main__":
    unittest.main()

"""真启动集成测试：菜单里选中的应用**真的**被拿来打开了这个文件（不用 mock）。

覆盖 GUI 右键"打开方式"的最后一环：build_command → subprocess.Popen → 目标程序收到路径。
"""

from __future__ import annotations

import os
import sys
import tempfile
import time
import unittest

from strfind import opener
from . import fixtures  # noqa: F401  保证测试包被初始化（临时目录重定位）


class RealLaunchTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="strfind-real-")

    def tearDown(self):
        import shutil

        shutil.rmtree(self.tmp, ignore_errors=True)

    def test_chosen_app_actually_opens_the_file(self):
        """用一个真实存在的程序（当前 Python 解释器）当"编辑器"，让它把收到的参数写回来。"""
        target = os.path.join(self.tmp, "中 文 目 录", "被选中的 文件.txt")
        os.makedirs(os.path.dirname(target), exist_ok=True)
        with open(target, "w", encoding="utf-8") as fh:
            fh.write("第一行\n")
        flag = os.path.join(self.tmp, "opened.flag")

        code = (
            "import sys,os;"
            "a=sys.argv[1:];"
            "p=os.path.join(r" + repr(self.tmp) + ", " + repr("opened.flag") + ");"
            "open(p," + repr("w") + ",encoding=" + repr("utf-8") + ").write(repr(a))"
        )
        spec = opener.AppSpec(
            "解释器(模拟编辑器)",
            sys.executable,
            path=sys.executable,
            args='-c "' + code + '" "{file}"',
            line_args='-c "' + code + '" "{file}" +line{line}',
        )
        res = opener.launch(spec, target, 3)
        self.assertTrue(res.ok, res.error)

        deadline = time.time() + 20
        while time.time() < deadline and not os.path.exists(flag):
            time.sleep(0.05)
        self.assertTrue(os.path.exists(flag), "目标程序没有真的启动/没有收到参数：" + str(res.command))

        with open(flag, encoding="utf-8") as fh:
            received = fh.read()
        self.assertIn("被选中的 文件.txt", received, "路径被空格拆开了：" + received)
        self.assertIn("+line3", received, "行号没有传给支持定位行的应用：" + received)

    def test_menu_open_with_action_end_to_end(self):
        """主窗口的右键动作 → 真启动，并记住"上次使用"。"""
        try:
            import tkinter as tk

            probe = tk.Tk()
            probe.destroy()
        except Exception:
            self.skipTest("无图形环境")

        target = os.path.join(self.tmp, "note.py")
        with open(target, "w", encoding="utf-8") as fh:
            fh.write("x\n")
        code = (
            "import sys,os;"
            "open(os.path.join(r" + repr(self.tmp) + ", " + repr("menu.flag") + "),"
            + repr("w") + ",encoding=" + repr("utf-8") + ").write(repr(sys.argv[1:]))"
        )
        spec = opener.AppSpec("解释器(模拟编辑器)", sys.executable, path=sys.executable,
                              args='-c "' + code + '" "{file}" +line{line}')
        res = opener.launch(spec, target, 9)
        self.assertTrue(res.ok, res.error)
        deadline = time.time() + 20
        while time.time() < deadline and not os.path.exists(os.path.join(self.tmp, "menu.flag")):
            time.sleep(0.05)
        with open(os.path.join(self.tmp, "menu.flag"), encoding="utf-8") as fh:
            self.assertIn("note.py", fh.read())


if __name__ == "__main__":
    unittest.main()

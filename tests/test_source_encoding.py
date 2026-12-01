"""源码编码完整性检查（真实事故换来的闸门）。

事故经过：用 PowerShell 的 ``Get-Content`` / ``Set-Content`` 改写源文件时，UTF-8 字节被按
系统的 GBK 代码页解码再写回，结果整个文件的中文变成乱码并直接语法错误。功能测试只断言界面
文案，未必能指出"是编码被损坏了"，所以单独设这道闸门。三条检查都足够硬，不会误伤正常中文：

1. 所有 ``.py`` 必须能按 UTF-8 解码；
2. 不得残留替换字符 U+FFFD——错误编码往返一定会产生它（本次事故里就有几百个）；
3. 必须能编译——乱码常常直接把字符串字面量的引号吃掉，语法当场崩掉。

（曾用"按 GBK 编码后能否再解成 UTF-8"做乱码探针，实测对正常中文也会误报，已删除：
 宁可少一条启发式，也不要一条会骗人的检查。）

顺带一条教训：**改源文件一律用 Python，不要用 shell 的读写命令。**
"""

from __future__ import annotations

import os
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP_DIRS = {"__pycache__", ".test-tmp", ".strfind", ".git", "build", "dist",
             ".buildtmp", ".shots", "node_modules"}


def python_files():
    for base, dirs, files in os.walk(ROOT):
        dirs[:] = [d for d in dirs if d not in SKIP_DIRS]
        for name in sorted(files):
            if name.endswith(".py"):
                yield os.path.join(base, name)


class SourceEncodingTest(unittest.TestCase):
    def test_all_python_sources_are_valid_utf8(self):
        checked = 0
        for path in python_files():
            rel = os.path.relpath(path, ROOT)
            with self.subTest(path=rel):
                raw = open(path, "rb").read()
                try:
                    raw.decode("utf-8")
                except UnicodeDecodeError as exc:
                    self.fail(f"{rel} 不是合法 UTF-8：{exc}")
                checked += 1
        self.assertGreaterEqual(checked, 20, f"只扫到 {checked} 个源文件，遍历逻辑可能失效")

    def test_no_replacement_characters(self):
        """U+FFFD 是错误编码往返的指纹，正常源码里不该出现。"""
        bad = []
        for path in python_files():
            text = open(path, "rb").read().decode("utf-8", errors="replace")
            if "\ufffd" in text:
                bad.append(os.path.relpath(path, ROOT))
        self.assertEqual(bad, [], f"这些文件含 U+FFFD，疑似被编码往返损坏：{bad}")

    def test_all_python_sources_compile(self):
        for path in python_files():
            rel = os.path.relpath(path, ROOT)
            source = open(path, encoding="utf-8").read()
            try:
                compile(source, path, "exec")
            except SyntaxError as exc:
                self.fail(f"{rel} 无法编译：{exc}")

    def test_main_window_title_is_readable(self):
        import strfind.ui.main_window as mw

        self.assertTrue(mw.APP_TITLE.startswith("StrFind"))
        self.assertIn("字符串查找", mw.APP_TITLE)


if __name__ == "__main__":
    unittest.main()

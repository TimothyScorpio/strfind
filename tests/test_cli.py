"""端到端测试：子进程跑 ``python -m strfind --cli``，机器断言 R2/R3/R4。"""

from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

from . import fixtures

PROJECT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


class CliTestCase(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.mkdtemp(prefix="strfind-cli-")
        cls.root = fixtures.build(cls.tmp)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def cli(self, *args: str, expect: int = 0) -> subprocess.CompletedProcess:
        proc = subprocess.run(
            [sys.executable, "-m", "strfind", *args],
            cwd=PROJECT,
            capture_output=True,
            text=True,
            encoding="utf-8",
            env={**os.environ, "PYTHONIOENCODING": "utf-8", "PYTHONPATH": PROJECT},
            timeout=180,
        )
        if expect is not None:
            self.assertEqual(proc.returncode, expect, f"stdout={proc.stdout}\nstderr={proc.stderr}")
        return proc

    def json_search(self, *args: str) -> dict:
        proc = self.cli("--cli", "--json", "--root", self.root, *args)
        return json.loads(proc.stdout)

    # ------------------------------------------------------------------ #
    def test_json_counts_match_expectations(self):
        """R4：JSON 输出里每个文件的匹配数量与手工期望完全一致。"""
        data = self.json_search("--query", "TODO")
        got = {f["relpath"]: (f["occurrences"], f["hit_lines"]) for f in data["files"]}
        self.assertEqual(got, {k: v for k, v in fixtures.EXPECT_TODO.items()})
        self.assertEqual(data["stats"]["occurrences"], sum(v[0] for v in fixtures.EXPECT_TODO.values()))
        self.assertEqual(data["stats"]["files_matched"], len(fixtures.EXPECT_TODO))
        self.assertEqual(data["stats"]["errors"], [])
        self.assertIn("字面量", data["mode"])

    def test_json_context_window_is_ten_lines(self):
        """R3：默认上下 10 行；边界处自动裁剪。"""
        data = self.json_search("--query", "TODO middle marker")
        entry = data["files"][0]
        win = entry["windows"]["50"]
        self.assertEqual((win["first_line"], win["last_line"]), (40, 60))
        self.assertEqual(len(win["lines"]), 21)
        self.assertEqual(win["lines"][0]["line"], 40)
        self.assertEqual(win["center_line"], 50)
        self.assertIn("TODO middle marker", win["lines"][10]["text"])

    def test_json_context_at_file_boundaries(self):
        data = self.json_search("--query", "TODO first line")
        win = data["files"][0]["windows"]["1"]
        self.assertEqual(win["first_line"], 1)
        self.assertEqual(win["last_line"], 3)
        data = self.json_search("--query", "TODO last line")
        rel = os.path.join("misc", "tail.txt")
        entry = next(f for f in data["files"] if f["relpath"] == rel)
        win = entry["windows"]["12"]
        self.assertEqual((win["first_line"], win["last_line"]), (2, 12))

    def test_context_size_flag_changes_window(self):
        data = self.json_search("--query", "TODO middle marker", "--context", "2")
        win = data["files"][0]["windows"]["50"]
        self.assertEqual((win["first_line"], win["last_line"]), (48, 52))
        self.assertEqual(data["options"]["context_before"], 2)

    def test_regex_and_mode_flags(self):
        data = self.json_search("--query", r"TODO \d", "--regex")
        self.assertEqual([f["relpath"] for f in data["files"]], [os.path.join("src", "main.py")])
        self.assertEqual(data["files"][0]["occurrences"], 3)
        self.assertIn("正则", data["mode"])
        data = self.json_search("--query", "todo", "--case")
        self.assertEqual(data["files"][0]["occurrences"], 2)
        self.assertIn("区分大小写", data["mode"])
        data = self.json_search("--query", "cat", "--word")
        self.assertEqual(data["files"][0]["hit_lines"], 3)
        self.assertIn("全词", data["mode"])

    def test_include_exclude_filters(self):
        data = self.json_search("--query", "TODO", "--include", "*.py")
        self.assertEqual(
            sorted(f["relpath"] for f in data["files"]),
            sorted([os.path.join("src", "main.py"), os.path.join("src", "util", "helper.py")]),
        )
        data = self.json_search("--query", "TODO", "--exclude", "*.py,*.todo", "--top", "0")
        self.assertNotIn(os.path.join("src", "main.py"), [f["relpath"] for f in data["files"]])

    def test_no_recursive(self):
        data = self.json_search("--query", "TODO", "--no-recursive")
        self.assertEqual([f["relpath"] for f in data["files"]], ["root_note.txt"])

    def test_chinese_search_across_encodings(self):
        data = self.json_search("--query", "需要修复")
        got = {f["relpath"]: (f["occurrences"], f["hit_lines"]) for f in data["files"]}
        self.assertEqual(got, fixtures.EXPECT_QUERY["需要修复"])
        text_blob = json.dumps(data, ensure_ascii=False)
        self.assertIn("旧版文档", text_blob, "GBK 文件内容应正确解码输出")

    def test_text_output_contains_counts_and_context(self):
        proc = self.cli("--cli", "--root", self.root, "--query", "TODO middle", "--show-context", "--context", "2")
        out = proc.stdout
        self.assertIn("结果：", out)
        self.assertIn("上下文", out)
        self.assertIn("匹配 1 处 / 1 行", out)
        self.assertIn("L048", out)
        self.assertIn("L052", out)
        self.assertNotIn("L047", out)
        self.assertIn("▶", out)
        self.assertIn("个文件匹配", out)

    def test_no_match_message(self):
        proc = self.cli("--cli", "--root", self.root, "--query", "zzz-no-such-thing-zzz")
        self.assertIn("未找到匹配", proc.stdout)

    def test_binary_and_size_notes(self):
        data = self.json_search("--query", "TODO", "--include-binary")
        self.assertIn(os.path.join("bin", "blob.bin"), [f["relpath"] for f in data["files"]])
        data = self.json_search("--query", "TODO", "--max-mb", "0.001")
        self.assertNotIn(os.path.join("misc", "big.txt"), [f["relpath"] for f in data["files"]])
        self.assertGreaterEqual(data["stats"]["skipped"], 1)

    def test_bad_directory_exits_2(self):
        proc = self.cli("--cli", "--root", os.path.join(self.root, "nope"), "--query", "x", expect=2)
        self.assertIn("目录不存在", proc.stderr)

    def test_missing_query_exits_2(self):
        proc = self.cli("--cli", "--root", self.root, expect=2)
        self.assertIn("缺少搜索内容", proc.stderr)

    def test_invalid_regex_exits_2(self):
        proc = self.cli("--cli", "--root", self.root, "--query", "TODO(", "--regex", expect=2)
        self.assertIn("正则表达式错误", proc.stderr)

    def test_max_files_marks_limit(self):
        data = self.json_search("--query", "TODO", "--max-files", "2")
        self.assertTrue(data["stats"]["limit_reached"])
        self.assertLessEqual(len(data["files"]), 2)

    def test_help_and_version(self):
        self.assertIn("字符串查找工具", self.cli("--help").stdout)
        self.assertIn("StrFind", self.cli("--version").stdout)


if __name__ == "__main__":
    unittest.main()

"""搜索引测试：R2 匹配语义 + R4 匹配数量 + 过滤 + 取消 + 编码。"""

from __future__ import annotations

import os
import shutil
import tempfile
import threading
import unittest

from strfind.engine import SearchEngine, compile_query, iter_files, search_file
from strfind.models import SearchError, SearchOptions

from . import fixtures


def rel(root: str, path: str) -> str:
    return os.path.relpath(path, root)


class EngineTestCase(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.tmp = tempfile.mkdtemp(prefix="strfind-eng-")
        cls.root = fixtures.build(cls.tmp)

    @classmethod
    def tearDownClass(cls) -> None:
        shutil.rmtree(cls.tmp, ignore_errors=True)

    # ------------------------------------------------------------------ #
    def search(self, query: str = "TODO", **kw) -> tuple[list, object]:
        opts = SearchOptions(root=self.root, query=query, **kw)
        hits: list = []
        stats = SearchEngine(opts).search(on_file=hits.append)
        return hits, stats

    def as_map(self, hits) -> dict:
        return {rel(self.root, h.path): h for h in hits}

    # ------------------------------------------------------------------ #
    def test_counts_per_file_case_sensitive(self):
        """R4：每个文件都给出出现次数与命中行数，且与手工核对的期望一致。"""
        hits, stats = self.search("TODO", case_sensitive=True)
        got = {name: (h.occurrences, h.hit_lines) for name, h in self.as_map(hits).items()}
        expect = fixtures.EXPECT_TODO_CS
        self.assertEqual(got, expect, "每文件匹配数与期望不符")
        self.assertEqual(stats.files_matched, len(expect))
        self.assertEqual(stats.occurrences, sum(v[0] for v in expect.values()))
        self.assertEqual(stats.matched_lines, sum(v[1] for v in expect.values()))
        self.assertGreaterEqual(stats.files_scanned, len(fixtures.EXPECT_TODO))
        self.assertFalse(stats.cancelled)
        self.assertEqual(stats.errors, [])

    def test_noise_and_binary_are_excluded(self):
        hits, _ = self.search("TODO")
        names = set(self.as_map(hits))
        for bad in fixtures.MUST_NOT_APPEAR:
            self.assertNotIn(bad, names, f"{bad} 不该出现在结果里")

    def test_case_sensitivity(self):
        hits, _ = self.search("todo", case_sensitive=True)
        self.assertEqual({n: (h.occurrences, h.hit_lines) for n, h in self.as_map(hits).items()},
                         fixtures.EXPECT_QUERY["todo"])
        hits, _ = self.search("todo", case_sensitive=False)
        main = self.as_map(hits)[os.path.join("src", "main.py")]
        self.assertEqual((main.occurrences, main.hit_lines), (7, 6), "TODO + todo 合并后应 7 处 6 行")
        self.assertTrue(self.as_map(hits)[os.path.join("legacy", "utf16.txt")].occurrences == 2)

    def test_whole_word(self):
        for case, expect in ((True, (4, 3)), (False, (5, 3))):
            hits, _ = self.search("cat", whole_word=True, case_sensitive=case)
            got = self.as_map(hits)[os.path.join("misc", "word.txt")]
            self.assertEqual((got.occurrences, got.hit_lines), expect, f"case_sensitive={case}")
        hits, _ = self.search("cat", whole_word=False, case_sensitive=True)
        got = self.as_map(hits)[os.path.join("misc", "word.txt")]
        self.assertEqual((got.occurrences, got.hit_lines), fixtures.EXPECT_QUERY["cat"][os.path.join("misc", "word.txt")])

    def test_regex_mode(self):
        hits, _ = self.search(r"TODO \d", use_regex=True)
        got = {n: (h.occurrences, h.hit_lines) for n, h in self.as_map(hits).items()}
        self.assertEqual(got, {os.path.join("src", "main.py"): (3, 3)})

    def test_regex_chinese_and_alternation(self):
        hits, _ = self.search("需要修复|TODO middle", use_regex=True, case_sensitive=True)
        got = {n: h.occurrences for n, h in self.as_map(hits).items()}
        self.assertEqual(got[os.path.join("docs", "说明.md")], 3)
        self.assertEqual(got[os.path.join("misc", "mid.txt")], 1)

    def test_invalid_regex_raises_search_error(self):
        with self.assertRaises(SearchError):
            SearchEngine(SearchOptions(root=self.root, query="TODO(", use_regex=True))
        with self.assertRaises(SearchError):
            SearchEngine(SearchOptions(root=self.root, query=""))

    def test_chinese_files_decoded_correctly(self):
        hits, _ = self.search("需要修复")
        got = {n: (h.occurrences, h.hit_lines) for n, h in self.as_map(hits).items()}
        self.assertEqual(got, fixtures.EXPECT_QUERY["需要修复"])
        gbk = self.as_map(hits)[os.path.join("legacy", "old_gbk.txt")]
        self.assertIn("gb", gbk.encoding.lower(), "GBK 文件应识别为 gb18030/gbk 系")
        self.assertIn("需要修复", gbk.hits[0].excerpt)

    def test_include_exclude_globs(self):
        hits, _ = self.search("TODO", include_globs=("*.py",))
        names = set(self.as_map(hits))
        self.assertEqual(names, {os.path.join("src", "main.py"), os.path.join("src", "util", "helper.py")})
        hits, _ = self.search("TODO", exclude_globs=("*.py", "*.todo"))
        self.assertNotIn(os.path.join("src", "main.py"), self.as_map(hits))

    def test_glob_list_expansion_of_bare_extension(self):
        from strfind.models import parse_glob_list

        self.assertEqual(parse_glob_list("py, md;txt"), ("*.py", "*.md", "*.txt"))

    def test_non_recursive_only_top_level(self):
        hits, _ = self.search("TODO", recursive=False)
        self.assertEqual(set(self.as_map(hits)), {"root_note.txt"})

    def test_exclude_dirs_custom(self):
        hits, _ = self.search("TODO", exclude_dirs=("legacy", "misc", "deep", "docs", "node_modules", ".git"))
        self.assertEqual(set(self.as_map(hits)), {os.path.join("src", "main.py"),
                                                 os.path.join("src", "util", "helper.py"),
                                                 os.path.join("src", "util", "notes.todo"),
                                                 "root_note.txt"})

    def test_too_large_files_skipped(self):
        hits, stats = self.search("TODO", max_file_mb=0.001)
        names = set(self.as_map(hits))
        self.assertNotIn(os.path.join("misc", "big.txt"), names)
        self.assertGreaterEqual(stats.skipped, 1)

    def test_binary_can_be_included(self):
        hits, _ = self.search("TODO", skip_binary=False)
        got = self.as_map(hits)[os.path.join("bin", "blob.bin")]
        self.assertEqual((got.occurrences, got.hit_lines), (2, 1))
        hits, _ = self.search("TODO", skip_binary=True)
        self.assertNotIn(os.path.join("bin", "blob.bin"), self.as_map(hits))

    def test_line_numbers_spans_and_excerpt(self):
        hits, _ = self.search("TODO", case_sensitive=True)  # 只看大写 TODO 的行号
        main = self.as_map(hits)[os.path.join("src", "main.py")]
        line_hit = main.line_hit(12)
        self.assertIsNotNone(line_hit)
        self.assertEqual(line_hit.count, 1)
        self.assertEqual(line_hit.spans, ((6, 10),))
        self.assertIn("# TODO: wire up logging", line_hit.excerpt)
        self.assertTrue(all(h.line_no >= 1 for h in main.hits))
        self.assertEqual(sorted(h.line_no for h in main.hits), [6, 7, 8, 12, 18])

    def test_crlf_and_no_trailing_newline_line_numbers(self):
        hits, _ = self.search("TODO")
        m = self.as_map(hits)
        self.assertEqual(m[os.path.join("misc", "crlf.txt")].hits[0].line_no, 1)
        self.assertEqual(m[os.path.join("misc", "tail.txt")].hits[0].line_no, 12)
        self.assertEqual(m[os.path.join("misc", "nonewline.txt")].hits[0].line_no, 1)

    def test_progress_callback_and_snapshot(self):
        seen = []
        opts = SearchOptions(root=self.root, query="TODO")
        stats = SearchEngine(opts).search(on_progress=lambda s: seen.append(s))
        self.assertTrue(seen)
        self.assertIsInstance(seen[-1].files_scanned, int)
        self.assertEqual(seen[-1].occurrences, stats.occurrences)
        seen[-1].files_scanned = -12345  # 快照必须独立，不能污染真实统计
        self.assertNotEqual(stats.files_scanned, -12345)

    def test_cancel_stops_scan(self):
        big = tempfile.mkdtemp(prefix="strfind-cancel-")
        try:
            for i in range(600):
                with open(os.path.join(big, f"f{i:04d}.txt"), "w", encoding="utf-8") as fh:
                    fh.write(("x" * 200 + " TODO\n") * 20)
            cancel = threading.Event()
            cancel.set()
            stats = SearchEngine(SearchOptions(root=big, query="TODO")).search(cancel=cancel)
            self.assertTrue(stats.cancelled)
            self.assertLess(stats.files_scanned, 600)
        finally:
            shutil.rmtree(big, ignore_errors=True)

    def test_max_files_limit(self):
        hits, stats = self.search("TODO", max_files=3)
        self.assertTrue(stats.limit_reached)
        self.assertLessEqual(len(hits), 3)
        self.assertLessEqual(stats.files_matched, 3)

    def test_missing_directory_raises(self):
        engine = SearchEngine(SearchOptions(root=os.path.join(self.root, "nope"), query="TODO"))
        with self.assertRaises(SearchError):
            engine.search()

    def test_iter_files_prunes_and_filters(self):
        opts = SearchOptions(root=self.root, query="TODO", include_globs=("*.py",))
        paths = [rel(self.root, p) for p, _ in iter_files(self.root, opts)]
        self.assertIn(os.path.join("src", "main.py"), paths)
        self.assertNotIn(os.path.join("node_modules", "skip.py"), paths)
        self.assertNotIn(os.path.join(".git", "config"), paths)

    def test_search_file_direct_api(self):
        opts = SearchOptions(root=self.root, query="TODO")
        pattern = compile_query(opts)
        path = os.path.join(self.root, "misc", "top.txt")
        res = search_file(path, os.path.getsize(path), pattern, opts)
        self.assertIsNotNone(res.hit)
        self.assertEqual(res.hit.occurrences, 1)
        self.assertIsNone(res.note)
        binary = os.path.join(self.root, "bin", "blob.bin")
        res = search_file(binary, os.path.getsize(binary), pattern, opts)
        self.assertIsNone(res.hit)
        self.assertEqual(res.note, "binary")

    def test_unreadable_path_is_reported_not_fatal(self):
        """不可读路径（这里是目录）只记错误，不能抛异常终止搜索。"""
        opts = SearchOptions(root=self.root, query="TODO")
        pattern = compile_query(opts)
        res = search_file(os.path.join(self.root, "src"), 100, pattern, opts)
        self.assertIsNone(res.hit)
        self.assertNotIn(res.note, (None, "binary", "empty", "too-large"))


if __name__ == "__main__":
    unittest.main()

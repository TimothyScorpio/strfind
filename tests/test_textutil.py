"""文本层测试：二进制探测、编码识别、行拆分、±N 行窗口 (R3)。"""

from __future__ import annotations

import codecs
import os
import shutil
import tempfile
import unittest

from strfind.textutil import (
    MAX_LINE_DISPLAY,
    TextCache,
    decode_bytes,
    read_lines,
    read_window,
    sniff_is_binary,
    split_lines,
)


class SniffTest(unittest.TestCase):
    def test_empty_is_not_binary(self):
        self.assertFalse(sniff_is_binary(b""))

    def test_nul_means_binary(self):
        self.assertTrue(sniff_is_binary(b"hello\x00world"))

    def test_plain_text_is_not_binary(self):
        self.assertFalse(sniff_is_binary("中文 abc\r\n\ttab".encode("utf-8")))

    def test_mostly_control_bytes_is_binary(self):
        self.assertTrue(sniff_is_binary(bytes(range(1, 32)) * 20))

    def test_utf16_with_bom_is_text_not_binary(self):
        """UTF-16 里 ASCII 字符带 NUL 高位字节，不能因此判二进制。"""
        data = codecs.BOM_UTF16_LE + "UTF16 TODO here".encode("utf-16-le")
        self.assertFalse(sniff_is_binary(data))

    def test_utf16_without_bom_is_text_not_binary(self):
        data = "UTF16 TODO here".encode("utf-16-le")
        self.assertTrue(b"\x00" in data)
        self.assertFalse(sniff_is_binary(data))

    def test_real_binary_still_binary(self):
        data = b"\x7f\x00\x00\x00\x01\x02\x03\x00\x00\x04\x05\x00\x06\x07\x00\x08"
        self.assertTrue(sniff_is_binary(data))


class DecodeTest(unittest.TestCase):
    def test_utf8(self):
        text, enc = decode_bytes("中文 TODO".encode("utf-8"))
        self.assertEqual((text, enc), ("中文 TODO", "utf-8"))

    def test_bom_utf8sig(self):
        text, enc = decode_bytes(codecs.BOM_UTF8 + "中文".encode("utf-8"))
        self.assertEqual(enc, "utf-8-sig")
        self.assertEqual(text, "中文")
        self.assertFalse(text.startswith("\ufeff"))

    def test_bom_utf16le_and_be(self):
        for bom, enc in ((codecs.BOM_UTF16_LE, "utf-16-le"), (codecs.BOM_UTF16_BE, "utf-16-be")):
            text, got = decode_bytes(bom + "中文".encode("utf-16-le" if enc.endswith("le") else "utf-16-be"))
            self.assertEqual(got, enc)
            self.assertEqual(text, "中文")

    def test_bom_utf32_beats_utf16_prefix(self):
        text, enc = decode_bytes(codecs.BOM_UTF32_LE + "中文".encode("utf-32-le"))
        self.assertEqual(enc, "utf-32-le")
        self.assertEqual(text, "中文")

    def test_gbk_without_bom(self):
        data = "旧版文档：需要修复这行".encode("gb18030")
        text, enc = decode_bytes(data)
        self.assertIn("gb", enc)
        self.assertEqual(text, "旧版文档：需要修复这行")

    def test_cp1252_fallback(self):
        data = "café résumé".encode("cp1252")
        text, enc = decode_bytes(data)
        self.assertNotIn("\ufffd", text)

    def test_undecodable_uses_replace_and_marks_encoding(self):
        text, enc = decode_bytes(b"abc\x81!")
        self.assertTrue(enc.endswith("?"), f"兜底解码要标记编码，实际 {enc}")
        self.assertIn("abc", text)

    def test_forced_encoding_wins_then_falls_back(self):
        data = "中文".encode("gb18030")
        text, enc = decode_bytes(data, forced="gbk")
        self.assertEqual((text, enc), ("中文", "gbk"))
        text, enc = decode_bytes(data, forced="utf-8")  # 解码失败 → 自动探测
        self.assertNotEqual(enc, "utf-8")
        self.assertEqual(text, "中文")

    def test_unknown_forced_encoding_does_not_crash(self):
        text, enc = decode_bytes(b"hello", forced="not-a-codec")
        self.assertEqual(text, "hello")


class SplitLinesTest(unittest.TestCase):
    def test_crlf_and_cr_normalized(self):
        self.assertEqual(split_lines("a\r\nb\rc\n"), ["a", "b", "c"])

    def test_trailing_newline_does_not_add_empty_line(self):
        self.assertEqual(split_lines("a\nb\n"), ["a", "b"])
        self.assertEqual(split_lines("a\nb"), ["a", "b"])

    def test_empty_text(self):
        self.assertEqual(split_lines(""), [])

    def test_unicode_line_separators_are_not_line_breaks(self):
        # \x0b/\x0c/\u2028 不按行拆分，保证行号与主流编辑器一致
        self.assertEqual(split_lines("a\x0bb\u2028c"), ["a\x0bb\u2028c"])


class WindowTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.mkdtemp(prefix="strfind-win-")

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def write(self, name, text, encoding="utf-8"):
        path = os.path.join(self.tmp, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as fh:
            fh.write(text.encode(encoding))
        return path

    def test_default_is_ten_lines_each_side(self):
        path = self.write("mid.txt", "".join(f"L{i:03d}\n" for i in range(1, 101)))
        win = read_window(path, 50)
        self.assertEqual((win.first_line, win.last_line), (40, 60))
        self.assertEqual(len(win.lines), 21)
        self.assertEqual(win.lines[0], (40, "L040"))
        self.assertEqual(win.lines[-1], (60, "L060"))
        self.assertEqual(win.center_line, 50)
        self.assertEqual(win.total_lines, 100)

    def test_top_of_file_clips_before(self):
        path = self.write("top.txt", "A\nB\nC\nD\n")
        win = read_window(path, 1, before=10, after=2)
        self.assertEqual((win.first_line, win.last_line), (1, 3))
        self.assertEqual([n for n, _ in win.lines], [1, 2, 3])

    def test_end_of_file_clips_after(self):
        path = self.write("tail.txt", "".join(f"L{i}\n" for i in range(1, 13)))
        win = read_window(path, 12, before=10, after=10)
        self.assertEqual((win.first_line, win.last_line), (2, 12))

    def test_short_file(self):
        path = self.write("tiny.txt", "only\nline\n")
        win = read_window(path, 1, before=10, after=10)
        self.assertEqual([n for n, _ in win.lines], [1, 2])

    def test_center_line_out_of_range_clamped(self):
        path = self.write("clamp.txt", "a\nb\nc\n")
        win = read_window(path, 999)
        self.assertEqual(win.center_line, 3)
        self.assertEqual(win.last_line, 3)

    def test_zero_context_shows_single_line(self):
        path = self.write("zero.txt", "a\nb\nc\n")
        win = read_window(path, 2, before=0, after=0)
        self.assertEqual(win.lines, ((2, "b"),))

    def test_custom_context_sizes(self):
        path = self.write("custom.txt", "".join(f"{i}\n" for i in range(1, 101)))
        win = read_window(path, 50, before=3, after=1)
        self.assertEqual((win.first_line, win.last_line), (47, 51))

    def test_long_line_truncated(self):
        path = self.write("long.txt", "x" * 5000 + "\n")
        win = read_window(path, 1)
        text = win.lines[0][1]
        self.assertLessEqual(len(text), MAX_LINE_DISPLAY + 40)
        self.assertIn("行已截断", text)

    def test_missing_file_returns_error_window(self):
        win = read_window(os.path.join(self.tmp, "nope.txt"), 1)
        self.assertFalse(win.ok)
        self.assertIn("不存在", win.error)

    def test_empty_file(self):
        path = self.write("empty.txt", "")
        win = read_window(path, 1)
        self.assertEqual(win.total_lines, 0)

    def test_truncated_when_max_bytes_exceeded(self):
        path = self.write("big.txt", ("line\n" * 5000))
        win = read_window(path, 3, max_bytes=200)
        self.assertTrue(win.truncated)
        self.assertLess(win.total_lines, 5000)

    def test_crlf_line_numbers_match_editors(self):
        path = self.write("crlf.txt", "a\r\nb\r\nc\r\n")
        win = read_window(path, 2, before=1, after=1)
        self.assertEqual(win.lines, ((1, "a"), (2, "b"), (3, "c")))


class TextCacheTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="strfind-cache-")
        self.path = os.path.join(self.tmp, "a.txt")
        with open(self.path, "w", encoding="utf-8") as fh:
            fh.write("first\nsecond\n")

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def test_cache_hit_avoids_reread(self):
        cache = TextCache(capacity=2)
        lines, enc, trunc = cache.lines(self.path)
        self.assertEqual(lines, ["first", "second"])
        self.assertEqual(len(cache), 1)
        with open(self.path, "w", encoding="utf-8") as fh:
            fh.write("changed\n")
        lines, _, _ = cache.lines(self.path)  # mtime+size 变了 → 重新读
        self.assertEqual(lines, ["changed"])

    def test_lru_eviction(self):
        cache = TextCache(capacity=1)
        cache.lines(self.path)
        other = os.path.join(self.tmp, "b.txt")
        with open(other, "w", encoding="utf-8") as fh:
            fh.write("b\n")
        cache.lines(other)
        self.assertEqual(len(cache), 1)

    def test_read_lines_reports_bytes_and_encoding(self):
        lines, enc, size, trunc = read_lines(self.path)
        self.assertEqual(enc, "utf-8")
        self.assertEqual(size, os.path.getsize(self.path))  # 文本模式写入会转换换行，别硬编码字节数
        self.assertFalse(trunc)
        self.assertEqual(lines, ["first", "second"])


if __name__ == "__main__":
    unittest.main()

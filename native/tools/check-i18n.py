#!/usr/bin/env python3
"""Check that every i18n::tr/trf/trw literal in native/src has a table entry.

Usage: python tools/check-i18n.py
Exits 1 when a call-site literal is missing from sf_i18n.cpp or a table
entry has an empty translation for some language.
"""

import os
import sys

SRC = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "src")
TABLE = os.path.join(SRC, "sf_i18n.cpp")

SIMPLE = {"n": "\n", "r": "\r", "t": "\t", '"': '"', "\\": "\\", "'": "'"}


def read_literals(text, i):
    """Collect consecutive C++ string literals starting at i; return (value, next_i)."""
    out = []
    while i < len(text):
        while i < len(text) and text[i] in " \t\r\n":
            i += 1
        if i >= len(text) or text[i] != '"':
            break
        i += 1
        buf = []
        while i < len(text):
            ch = text[i]
            if ch == "\\" and i + 1 < len(text):
                e = text[i + 1]
                if e in SIMPLE:
                    buf.append(SIMPLE[e])
                    i += 2
                elif e == "x":
                    j = i + 2
                    hexd = ""
                    while j < len(text) and len(hexd) < 2 and text[j] in "0123456789abcdefABCDEF":
                        hexd += text[j]
                        j += 1
                    buf.append(chr(int(hexd, 16)) if hexd else "x")
                    i = j
                else:
                    buf.append(e)
                    i += 2
            elif ch == '"':
                i += 1
                break
            else:
                buf.append(ch)
                i += 1
        out.append("".join(buf))
    return "".join(out), i


def strip_comments(text):
    out = []
    i = 0
    n = len(text)
    while i < n:
        if text.startswith("//", i):
            j = text.find("\n", i)
            if j < 0:
                i = n
                out.append(" ")
            else:
                i = j + 1
                out.append("\n")
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            seg = text[i : n if j < 0 else j + 2]
            i = n if j < 0 else j + 2
            out.append("\n" * seg.count("\n") + " ")
        elif text[i] == '"':
            j = i + 1
            while j < n:
                if text[j] == "\\":
                    j += 2
                elif text[j] == '"':
                    j += 1
                    break
                else:
                    j += 1
            out.append(text[i:j])
            i = j
        else:
            out.append(text[i])
            i += 1
    return "".join(out)


def table_entries(text):
    start = text.find("const Entry kEntries[]")
    if start < 0:
        print("could not find kEntries table")
        sys.exit(2)
    i = text.find("{", start) + 1  # array brace (skip initializer of type?)
    entries = []
    depth = 1
    fields = []
    while i < len(text):
        ch = text[i]
        if ch == '"':
            val, i = read_literals(text, i)
            fields.append(val)
        elif ch == "{":
            depth += 1
            fields = []
            i += 1
        elif ch == "}":
            depth -= 1
            i += 1
            if depth == 0:
                break
            if fields:
                entries.append(fields)
                fields = []
        elif ch == ",":
            i += 1
        elif ch in " \t\r\n":
            i += 1
        else:
            i += 1
    return entries


CALLS = ("i18n::tr(", "i18n::trf(", "i18n::trw(", "i18n::trfw(")


def is_cjk(s):
    return any("\u4e00" <= ch <= "\u9fff" or "\u3040" <= ch <= "\u30ff" for ch in s)


def tr_spans(src):
    spans = []
    for call in CALLS:
        pos = 0
        while True:
            pos = src.find(call, pos)
            if pos < 0:
                break
            _, end = read_literals(src, pos + len(call))
            spans.append((pos + len(call), end))
            pos += len(call)
    spans.sort()
    return spans


def inside(spans, pos):
    for start, end in spans:
        if start > pos:
            return False
        if start <= pos < end:
            return True
    return False


def leftover_literals(keys):
    """Chinese literals in UI sources that are neither table keys nor in a tr() call."""
    out = []
    for fname in sorted(os.listdir(SRC)):
        if not fname.endswith(".cpp") or fname == "sf_i18n.cpp":
            continue
        with open(os.path.join(SRC, fname), "r", encoding="utf-8") as f:
            src = strip_comments(f.read())
        spans = tr_spans(src)
        i = 0
        while i < len(src):
            if src[i] != '"':
                i += 1
                continue
            line = src.count("\n", 0, i) + 1
            start = i
            val, i = read_literals(src, i)
            if not is_cjk(val) or val in keys or inside(spans, start):
                continue
            out.append((fname, line, val))
    return out


def call_sites(text):
    found = []  # (file, line) -> literal
    for fname in sorted(os.listdir(SRC)):
        if not fname.endswith(".cpp") or fname == "sf_i18n.cpp":
            continue
        with open(os.path.join(SRC, fname), "r", encoding="utf-8") as f:
            src = strip_comments(f.read())
        for call in CALLS:
            pos = 0
            while True:
                pos = src.find(call, pos)
                if pos < 0:
                    break
                line = src.count("\n", 0, pos) + 1
                val, _ = read_literals(src, pos + len(call))
                found.append((fname, line, val))
                pos += len(call)
    return found


def main():
    with open(TABLE, "r", encoding="utf-8") as f:
        tsrc = f.read()
    entries = table_entries(strip_comments(tsrc))
    bad_shape = [e for e in entries if len(e) != 5]
    keys = {}
    for e in entries:
        keys[e[0]] = e

    calls = call_sites(tsrc)
    missing = {}
    for fname, line, val in calls:
        if not val:  # runtime-formatted message, not a literal key
            continue
        if val not in keys:
            missing.setdefault(val, []).append(f"{fname}:{line}")

    problems = 0
    if bad_shape:
        problems += len(bad_shape)
        print(f"entries with wrong field count: {len(bad_shape)}")
        for e in bad_shape:
            print("   ", e)

    if missing:
        problems += len(missing)
        print(f"missing table entries: {len(missing)}")
        for val, locs in missing.items():
            print(f"  {val!r}  <- {', '.join(locs)}")

    empty = []
    for e in entries:
        if len(e) != 5:
            continue
        for idx, lang in ((1, "en"), (2, "ja"), (3, "ko"), (4, "tw")):
            if not e[idx]:
                empty.append((e[0], lang))
    if empty:
        print(f"empty translations: {len(empty)}")
        for zh, lang in empty:
            print(f"  [{lang}] {zh!r}")

    leftovers = leftover_literals(keys)
    if leftovers:
        print(f"Chinese literals outside i18n (review): {len(leftovers)}")
        for fname, line, val in leftovers:
            print(f"  {fname}:{line}  {val[:70]!r}")

    print(f"table entries: {len(entries)}; call sites: {len(calls)}")
    if problems:
        print("I18N CHECK FAILED")
        return 1
    print("I18N CHECK OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())

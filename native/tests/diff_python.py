#!/usr/bin/env python3
# -*- coding: utf-8 -*-
r"""差分验证：同一份样本目录，让 **Python 版** 与 **C++ 版** 跑完全相同的 --cli --json
参数，逐字段比对输出。这是整个重写工程最重要的验收手段——它不是"看起来能跑"，
而是"和参照实现每个计数、每个窗口、每段文本都一致"。

用法：
    python native/tests/diff_python.py                 # 全部用例
    python native/tests/diff_python.py --exe dist\StrFind.exe
"""
from __future__ import annotations

import argparse
import copy
import json
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
NATIVE = os.path.dirname(HERE)
PROJ = os.path.dirname(NATIVE)
sys.path.insert(0, PROJ)

from tests import fixtures  # noqa: E402  样本目录 + 期望计数

PY = [sys.executable, "-m", "strfind"]

# 每次跑都会变的字段，比对前统一抹掉
VOLATILE = ("elapsed_s",)

CASES = [
    ("默认计数", ["--query", "TODO"]),
    ("区分大小写", ["--query", "TODO", "--case"]),
    ("忽略大小写小写词", ["--query", "todo", "--case"]),
    ("小写词不区分大小写", ["--query", "todo"]),
    ("上下文窗口中部门", ["--query", "TODO middle marker"]),
    ("上下文窗口文件头", ["--query", "TODO first line"]),
    ("上下文窗口文件尾", ["--query", "TODO last line"]),
    ("上下文行数 2", ["--query", "TODO middle marker", "--context", "2"]),
    ("上下文行数 0", ["--query", "TODO middle marker", "--context", "0"]),
    ("上下文不对称", ["--query", "TODO middle marker", "--context-before", "3", "--context-after", "1"]),
    ("正则 TODO \\d", ["--query", "TODO \\d", "--regex"]),
    ("正则中文交替", ["--query", "需要修复|TODO middle", "--regex", "--case"]),
    ("正则非法", ["--query", "TODO(", "--regex"]),
    ("全词 cat 区分大小写", ["--query", "cat", "--word", "--case"]),
    ("全词 cat", ["--query", "cat", "--word"]),
    ("非全词 cat 区分大小写", ["--query", "cat", "--case"]),
    ("非全词 cat", ["--query", "cat"]),
    ("include *.py", ["--query", "TODO", "--include", "*.py"]),
    ("exclude py+todo", ["--query", "TODO", "--exclude", "*.py,*.todo", "--top", "0"]),
    ("非递归", ["--query", "TODO", "--no-recursive"]),
    ("中文跨编码搜索", ["--query", "需要修复"]),
    ("GBK 关键词", ["--query", "旧版文档"]),
    ("含二进制", ["--query", "TODO", "--include-binary"]),
    ("体积上限", ["--query", "TODO", "--max-mb", "0.001"]),
    ("max-files 2", ["--query", "TODO", "--max-files", "2"]),
    ("NEEDLE 长行", ["--query", "NEEDLE"]),
    ("max-hits 1", ["--query", "TODO", "--max-hits", "1"]),
    ("top 3", ["--query", "TODO", "--top", "3"]),
    ("强制编码 utf-8", ["--query", "TODO", "--encoding", "utf-8"]),
    ("单线程", ["--query", "TODO", "--workers", "1"]),
    ("排除 legacy 目录", ["--query", "TODO", "--exclude-dir", "legacy"]),
    ("no-ignore-config", ["--query", "TODO", "--no-ignore-config"]),
    ("空关键字", ["--query", ""]),
    ("UTF-16 文件", ["--query", "UTF16"]),
    ("无结尾换行", ["--query", "trailing newline"]),
    # ↓ 这些是为了钉死单元测试挖出来的三个正则引擎缺陷而加的回归用例：
    #   lookaround 必须是零宽、反向引用要读对数字、"正则+全词"的包装要带感叹号。
    ("正则+全词 cat", ["--query", "cat", "--word", "--regex"]),
    ("正则+全词 cat 区分大小写", ["--query", "cat", "--word", "--regex", "--case"]),
    ("正则 负向前视 TODO(?! )", ["--query", "TODO(?! )", "--regex"]),
    ("正则 前视 cat(?!alog)", ["--query", "cat(?!alog)", "--regex", "--case"]),
    ("正则 肯定后视 (?<=TODO)\\s\\d", ["--query", "(?<=TODO)\\s\\d", "--regex"]),
    ("正则 否定后视 (?<![-\\w])cat", ["--query", "(?<![-\\w])cat", "--regex", "--case"]),
    ("正则 反向引用 (.)\\1", ["--query", "(.)\\1", "--regex"]),
    ("正则 分组反向引用 (T)(O)\\2\\1", ["--query", "(T)(O)\\2\\1", "--regex"]),
    ("正则 内联标志 (?i)todo", ["--query", "(?i)todo", "--case"]),
]

# 错误路径：只比退出码与 stderr 关键字（stderr 里的绝对路径每次不同）
ERROR_CASES = [
    ("目录不存在", ["--root", os.path.join("z:", "definitely-missing"), "--query", "TODO"], 2),
]


# 上限类用例天生不确定：命中 --max-files 时"扫到第几个文件停"取决于线程调度，
# 两个实现各自每次运行也会波动。这类只比 limit_reached 与文件数上限
# （与 test_engine.py 的断言强度一致）。
NONDETERMINISTIC = {"max-files 2"}


def strip_volatile(obj):
    obj = copy.deepcopy(obj)
    stats = obj.get("stats")
    if isinstance(stats, dict):
        for key in VOLATILE:
            if key in stats:
                stats[key] = None
    return obj


def diff_paths(a, b, path="$"):
    """递归比对，返回前若干处差异的路径描述。"""
    out = []
    if type(a) is not type(b):
        # int/float 混用不算类型错误
        if not (isinstance(a, (int, float)) and isinstance(b, (int, float))):
            out.append(f"{path}: 类型不同 {type(a).__name__} vs {type(b).__name__}")
            return out
    if isinstance(a, dict):
        for k in sorted(set(a) | set(b)):
            if k not in a:
                out.append(f"{path}.{k}: 只存在于 C++ 侧")
            elif k not in b:
                out.append(f"{path}.{k}: 只存在于 Python 侧")
            else:
                out.extend(diff_paths(a[k], b[k], f"{path}.{k}"))
    elif isinstance(a, list):
        if len(a) != len(b):
            out.append(f"{path}: 长度不同 {len(a)} vs {len(b)}")
        for i, (x, y) in enumerate(zip(a, b)):
            out.extend(diff_paths(x, y, f"{path}[{i}]"))
    elif isinstance(a, str):
        if a.replace("\\", "/") != b.replace("\\", "/"):
            out.append(f"{path}: 文本不同\n      python: {b!r}\n      c++   : {a!r}")
    elif a != b:
        out.append(f"{path}: {a!r} != {b!r}")
    return out


def run(cmd, cwd):
    p = subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    return p.returncode, p.stdout.decode("utf-8", "replace"), p.stderr.decode("utf-8", "replace")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=os.path.join(NATIVE, "dist", "StrFind.exe"))
    ap.add_argument("--keep", action="store_true", help="保留样本目录便于手工排查")
    args = ap.parse_args()

    exe = os.path.abspath(args.exe)
    if not os.path.isfile(exe):
        print(f"找不到 {exe}，先跑 native\\build.ps1")
        return 2

    tmp = tempfile.mkdtemp(prefix="strfind-diff-")
    root = os.path.join(tmp, "data")
    fixtures.build(root)

    passed = failed = 0
    failures = []
    for name, extra in CASES:
        base = ["--cli", "--json", "--root", root] + extra
        rc_py, so_py, se_py = run(PY + base, PROJ)
        rc_cc, so_cc, se_cc = run([exe] + base, NATIVE)

        tag = f"[{name}] {' '.join(extra)}"
        if rc_py != rc_cc:
            failed += 1
            failures.append(f"{tag}\n    退出码不同 python={rc_py} c++={rc_cc}\n    c++ stderr: {se_cc[:300]}")
            continue
        if rc_py != 0:
            passed += 1  # 两边都判定失败，一致即可
            continue
        try:
            a = strip_volatile(json.loads(so_cc))
            b = strip_volatile(json.loads(so_py))
        except ValueError as exc:
            failed += 1
            failures.append(f"{tag}\n    JSON 解析失败：{exc}\n    前 300 字：{so_cc[:300]!r}")
            continue
        # 绝对路径里的临时目录名两边相同，可直接比；只把分隔符差异忽略
        if name in NONDETERMINISTIC:
            ok = (a["stats"]["limit_reached"] == b["stats"]["limit_reached"] is True
                  and len(a["files"]) <= 2 and len(b["files"]) <= 2)
            if ok:
                passed += 1
            else:
                failed += 1
                failures.append(f"{tag}\n    limit_reached/文件数上限不符："
                                f"c++={a['stats']['limit_reached']}/{len(a['files'])} "
                                f"python={b['stats']['limit_reached']}/{len(b['files'])}")
            continue
        diffs = diff_paths(a, b)
        if diffs:
            failed += 1
            failures.append(f"{tag}\n    " + "\n    ".join(diffs[:12]) +
                            (f"\n    …共 {len(diffs)} 处" if len(diffs) > 12 else ""))
        else:
            passed += 1

    for name, extra, want_rc in ERROR_CASES:
        rc_py, _, _ = run(PY + ["--cli", "--json"] + extra, PROJ)
        rc_cc, _, _ = run([exe, "--cli", "--json"] + extra, NATIVE)
        if rc_py == rc_cc == want_rc:
            passed += 1
        else:
            failed += 1
            failures.append(f"[{name}] 退出码 python={rc_py} c++={rc_cc} 期望 {want_rc}")

    # 文本模式的关键字断言（对齐 test_cli.py 的文本用例）
    rc_py, so_py, _ = run(PY + ["--cli", "--root", root, "--query", "TODO middle",
                                "--show-context", "--context", "2"], PROJ)
    rc_cc, so_cc, _ = run([exe, "--cli", "--root", root, "--query", "TODO middle",
                           "--show-context", "--context", "2"], NATIVE)
    for needle in ("结果：", "上下文", "匹配 1 处 / 1 行", "L048", "L052", "▶", "个文件匹配"):
        ok_py, ok_cc = needle in so_py, needle in so_cc
        if ok_py and ok_cc:
            passed += 1
        else:
            failed += 1
            failures.append(f"[文本模式含 {needle!r}] python={ok_py} c++={ok_cc}")
    if ("L047" not in so_py) and ("L047" not in so_cc):
        passed += 1
    else:
        failed += 1
        failures.append("[文本模式不含 L047] 越界显示了上下文")

    rc_py, so_py, _ = run(PY + ["--cli", "--root", root, "--query", "zzz-无此内容-zzz"], PROJ)
    rc_cc, so_cc, _ = run([exe, "--cli", "--root", root, "--query", "zzz-无此内容-zzz"], NATIVE)
    if "未找到匹配" in so_py and "未找到匹配" in so_cc:
        passed += 1
    else:
        failed += 1
        failures.append("[文本模式 未找到匹配] 缺失")

    shutil.rmtree(tmp, ignore_errors=True) if not args.keep else print(f"样本目录保留在 {root}")

    print(f"\n差分结果：{passed} 通过 / {failed} 失败")
    for f in failures:
        print("\n✗ " + f)
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())

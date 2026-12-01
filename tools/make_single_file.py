# -*- coding: utf-8 -*-
"""把整个程序打成**一个文件**的 `dist/StrFind.pyz`。

    python tools/make_single_file.py     # 构建 .pyz/.pyw → 自动自检

程序不含任何图片/素材文件：关于页是纯文字（无打赏、无收款码），所以打包时不需要把
PNG 转 base64 塞进代码，zipapp 直接把包压起来即可。

单文件运行方式：

    py dist/StrFind.pyz                              # 图形界面
    py dist/StrFind.pyz --cli --root . --query TODO  # 命令行
    py dist/StrFind.pyz --selfcheck                  # 自检（打包产物用退出码判定成败）

需要"对方连 Python 都不用装"的单文件 exe，请用 `tools/build_exe.py`。
"""
from __future__ import annotations

import os
import shutil
import subprocess
import sys
import tempfile
import uuid
import zipapp

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)                       # 项目根：strfind/
PKG = os.path.join(ROOT, "strfind")                # 包目录
DIST = os.path.join(ROOT, "dist")
PYZ = os.path.join(DIST, "StrFind.pyz")
PYW = os.path.join(DIST, "StrFind.pyw")     # 同一内容换个扩展名：双击直接跑 GUI

ROOT_MAIN = '''\
#!/usr/bin/env python3
"""zipapp 入口：`python StrFind.pyz` 会执行这个文件。"""
import sys

from strfind.cli import main

if __name__ == "__main__":
    sys.exit(main())
'''


def io_open(path: str, mode: str):
    """统一按 UTF-8 / LF 读写源码。"""
    return open(path, mode, encoding="utf-8", newline="\n")


def build_pyz() -> str:
    """把包复制成 `staging/strfind/…` + 根 `__main__.py`，再压成一个 .pyz。

    staging 目录不要用 ``tempfile.mkdtemp()``：它按 0o700 建目录，某些 Windows 策略下连
    本进程都无法在其中创建子目录（WinError 5），``copytree`` 会直接失败。
    """
    os.makedirs(DIST, exist_ok=True)
    staging = os.path.join(ROOT, ".pyz-staging-" + uuid.uuid4().hex[:8])
    os.makedirs(staging, exist_ok=False)
    try:
        shutil.copytree(PKG, os.path.join(staging, "strfind"),
                        ignore=shutil.ignore_patterns("__pycache__", ".test-tmp", ".strfind"))
        with io_open(os.path.join(staging, "__main__.py"), "w") as fh:
            fh.write(ROOT_MAIN)
        zipapp.create_archive(staging, target=PYZ, interpreter="/usr/bin/env python3",
                              compressed=True)
        # zipimport 认的是文件里的 zip 签名，不看扩展名；换成 .pyw 就能被 Windows
        # 关联到 pythonw.exe，双击运行且不会闪出黑色控制台窗口。
        shutil.copyfile(PYZ, PYW)
    finally:
        shutil.rmtree(staging, ignore_errors=True)
    return PYZ


def selfcheck(pyz: str) -> int:
    """用产物自己跑一遍 `--selfcheck`，以退出码判定这个单文件是不是真能用。"""
    report = os.path.join(tempfile.gettempdir(), "strfind-selfcheck.json")
    if os.path.exists(report):
        os.remove(report)
    proc = subprocess.run([sys.executable, pyz, "--selfcheck", "--selfcheck-json", report],
                          capture_output=True, text=True, encoding="utf-8", timeout=300)
    print(proc.stdout.strip())
    if proc.stderr.strip():
        print("stderr:", proc.stderr.strip()[:400])
    if os.path.isfile(report):
        with open(report, encoding="utf-8") as fh:
            print("自检报告:", fh.read().strip())
    return proc.returncode


def main(argv: list[str]) -> int:
    build_pyz()
    kb = os.path.getsize(PYZ) / 1024
    print("单文件已生成（同一个程序，两种用法）：")
    print("  dist/StrFind.pyw  %.0f KB  双击直接开界面（需要 Python 3.10+）" % kb)
    print("  dist/StrFind.pyz  %.0f KB  py StrFind.pyz --cli --root . --query TODO" % kb)
    print("---- 对 .pyw（双击用户拿到的那个）做自检 ----")
    return selfcheck(PYW)


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))

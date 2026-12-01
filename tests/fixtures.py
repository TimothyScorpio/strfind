"""自包含的测试样本目录生成器。

每个样本文件都带有**手工核对过的期望值**（``EXPECT`` / ``LINE_EXPECT``），
测试直接断言这些数字，从而独立验证 R3（±N 行预览）与 R4（匹配数量统计）。
"""

from __future__ import annotations

import os
from typing import Dict, Tuple

# --------------------------------------------------------------------------- #
# 样本内容：路径 -> (编码, 文本)
# --------------------------------------------------------------------------- #

MAIN_PY_LINES = [
    "#!/usr/bin/env python3",
    '"""Main entry."""',
    "import os",
    "import sys",
    "",
    "TODO_LIST = [",
    '    "fix parser",   # TODO 1',
    '    "add tests",    # TODO 2',
    "]",
    "",
    "def main(argv):",
    "    # TODO: wire up logging",
    "    if not argv:",
    '        print("usage")',
    "        return 1",
    "    for i, a in enumerate(argv):",
    "        print(i, a)",
    "        # TODO 3 in a deeper indent",
    "    return 0",
    "",
    'if __name__ == "__main__":',
    "    sys.exit(main(sys.argv[1:]))",
    'todo = "todo"',
]

CONTENT: Dict[str, Tuple[str, str]] = {
    # --- Python 源码：TODO 密集，行号已知 ---
    "src/main.py": ("utf-8", "\n".join(MAIN_PY_LINES) + "\n"),
    "src/util/helper.py": ("utf-8", "def helper():\n    # TODO: type hints\n    return 42\n"),
    # --- 中文 UTF-8 / GB18030 / UTF-16，验证编码识别 ---
    "docs/说明.md": (
        "utf-8",
        "# 项目说明\n\n本文件包含中文内容，用于验证编码识别。\n关键词：需要修复\n"
        "需要修复的地方很多，需要修复两处。\n结尾。\n",
    ),
    "legacy/old_gbk.txt": (
        "gb18030",
        "旧版文档（GBK 编码）\n这里也有需要修复的内容，需要修复两次。\n需要修复\n完\n",
    ),
    "legacy/utf16.txt": ("utf-16-le", "\ufeffUTF16 TODO here\n第二行 TODO 结束\n"),
    # --- 匹配数与上下文窗口用的小样本 ---
    "misc/top.txt": ("utf-8", "TODO first line\nl2\nl3\n"),
    "misc/tail.txt": ("utf-8", "".join(f"line {i}\n" for i in range(1, 12)) + "TODO last line\n"),
    "misc/mid.txt": (
        "utf-8",
        "".join(f"L{i:03d}\n" for i in range(1, 50)) + "TODO middle marker\n"
        + "".join(f"L{i:03d}\n" for i in range(51, 101)),
    ),
    "misc/crlf.txt": ("utf-8", "line1 TODO here\r\nline2\r\nline3\r\n"),
    "misc/nonewline.txt": ("utf-8", "TODO no trailing newline"),
    "misc/big.txt": (
        "utf-8",
        "".join(f"padding line {i} with some text to make the file bigger\n" for i in range(20))
        + "TODO big first\n"
        + "".join(f"padding line {i} with some text to make the file bigger\n" for i in range(20, 40))
        + "TODO big second\n"
        + "TODO big third\n",
    ),
    # --- 长行截断 ---
    "misc/long_line.txt": ("utf-8", "x" * 1200 + "NEEDLE" + "y" * 1400 + "\n"),
    # --- 全词匹配 ---
    "misc/word.txt": ("utf-8", "cat catalog concatenate\nThe cat sat.\ncat-cat CAT\n"),
    # --- 应被跳过：二进制 / 空文件 / 超大 / 噪声目录 ---
    "misc/empty.txt": ("utf-8", ""),
    "node_modules/skip.py": ("utf-8", "# TODO in node_modules should be ignored\n"),
    ".git/config": ("utf-8", "# TODO in .git should be ignored\n"),
    "deep/a/b/c/deep.txt": ("utf-8", "TODO deep file\nsecond line\n"),
    "root_note.txt": ("utf-8", "TODO at root level\nsecond line\n"),
    "src/util/notes.todo": ("utf-8", "TODO in a .todo file\nTODO again\nTODO thrice\n"),
}

#: 二进制样本（不走 CONTENT 的文本写入路径）
BINARY = {
    "bin/blob.bin": b"\x00\x01\x02TODO\x00\x01binary blob TODO\x00",
}

#: 默认选项下（跳过二进制/空/噪声目录，体积上限 10MB）搜索 ``TODO`` 的期望结果
#: 值 = (出现次数, 命中行数)
EXPECT_TODO: Dict[str, Tuple[int, int]] = {
    "root_note.txt": (1, 1),
    os.path.join("src", "main.py"): (7, 6),
    os.path.join("src", "util", "helper.py"): (1, 1),
    os.path.join("src", "util", "notes.todo"): (4, 3),
    os.path.join("legacy", "utf16.txt"): (2, 2),
    os.path.join("misc", "top.txt"): (1, 1),
    os.path.join("misc", "tail.txt"): (1, 1),
    os.path.join("misc", "mid.txt"): (1, 1),
    os.path.join("misc", "crlf.txt"): (1, 1),
    os.path.join("misc", "nonewline.txt"): (1, 1),
    os.path.join("misc", "big.txt"): (3, 3),
    os.path.join("deep", "a", "b", "c", "deep.txt"): (1, 1),
}

#: 同上，但 case_sensitive=True（默认忽略大小写会额外命中 todo / .todo）
EXPECT_TODO_CS: Dict[str, Tuple[int, int]] = {
    k: ((5, 5) if k == os.path.join("src", "main.py")
        else (3, 3) if k == os.path.join("src", "util", "notes.todo")
        else v)
    for k, v in EXPECT_TODO.items()
}


#: 搜索词 -> 期望 (出现次数, 命中行数)
EXPECT_QUERY: Dict[str, Dict[str, Tuple[int, int]]] = {
    "需要修复": {
        os.path.join("docs", "说明.md"): (3, 2),
        os.path.join("legacy", "old_gbk.txt"): (3, 2),
    },
    "todo": {  # 区分大小写：只命中小写 todo / .todo
        os.path.join("src", "main.py"): (2, 1),
        os.path.join("src", "util", "notes.todo"): (1, 1),
    },
    "cat": {  # 区分大小写、非全词
        os.path.join("misc", "word.txt"): (6, 3),
    },
    "NEEDLE": {
        os.path.join("misc", "long_line.txt"): (1, 1),
    },
    "TODO middle": {
        os.path.join("misc", "mid.txt"): (1, 1),
    },
}

#: 已知匹配点行号，用于上下文窗口断言
LINE_EXPECT = {
    os.path.join("misc", "top.txt"): 1,  # 文件开头 → 上方裁剪
    os.path.join("misc", "tail.txt"): 12,  # 文件结尾 → 下方裁剪
    os.path.join("misc", "mid.txt"): 50,  # 正中 → 完整 10 行上下文
    os.path.join("src", "main.py"): 12,
}

#: 必须被排除、绝不出现结果的路径
MUST_NOT_APPEAR = [
    os.path.join("node_modules", "skip.py"),
    os.path.join(".git", "config"),
    os.path.join("bin", "blob.bin"),
    os.path.join("misc", "empty.txt"),
]


def build(root: str) -> str:
    """在 ``root`` 下创建样本目录，返回 root。"""
    for rel, (enc, text) in CONTENT.items():
        path = os.path.join(root, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        if enc == "utf-16-le":
            data = text.encode("utf-16-le")
            if not data.startswith(b"\xff\xfe"):
                data = b"\xff\xfe" + data
        else:
            data = text.encode(enc, errors="strict") if text else b""
        with open(path, "wb") as fh:
            fh.write(data)
    for rel, data in BINARY.items():
        path = os.path.join(root, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as fh:
            fh.write(data)
    return root


def rel_paths(hits) -> Dict[str, object]:
    """把 FileHit 列表按相对路径整理，便于断言。"""
    return {hit.path: hit for hit in hits}

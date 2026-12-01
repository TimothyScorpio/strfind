"""测试包：把项目根目录加入 sys.path，并把临时目录放到工作区内。"""

import os
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if ROOT not in sys.path:
    sys.path.insert(0, ROOT)

# 部分沙箱环境禁止在 %TEMP% 下创建子目录（WinError 5），统一改用工作区内的 .test-tmp。
TMP_ROOT = os.path.join(ROOT, ".test-tmp")
_mkdtemp = tempfile.mkdtemp


def _workspace_mkdtemp(prefix="", suffix=None, dir=None, **kw):
    if dir is not None:
        return _mkdtemp(prefix=prefix, suffix=suffix, dir=dir, **kw)
    # 不用 tempfile.mkdtemp：它按 0o700 建目录，在某些 Windows 策略下
    # 连本进程都无法在该目录里继续建子目录（WinError 5）。
    import uuid


    os.makedirs(TMP_ROOT, exist_ok=True)
    base = os.path.join(TMP_ROOT, (prefix or "tmp-") + uuid.uuid4().hex[:10] + (suffix or ""))
    os.makedirs(base, exist_ok=False)
    return base


tempfile.mkdtemp = _workspace_mkdtemp

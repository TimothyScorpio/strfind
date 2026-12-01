r"""Windows "打开方式" 支持 (R5)：应用发现 + 命令模板 + 系统对话框。

三种打开途径
------------
1. **已知应用**：``KNOWN_APPS`` 内置常用编辑器/办公/浏览器，带"定位到行"的参数模板
   （``code -g "file:line"`` / ``notepad++ -n123 -a "file"`` / ``idea64 --line 123 "file"``）。
2. **注册表 App Paths**：枚举 ``HKLM``/``HKCU`` 的 ``…\CurrentVersion\App Paths``，
   把本机装过的程序列成"更多已注册应用"。
3. **系统"打开方式"对话框**：``rundll32.exe shell32.dll,OpenAs_RunDLL <file>``，
   以及 ``os.startfile`` 走默认程序。

所有对外函数都返回**命令列表**（纯函数、可单测），真正启动只发生在 :func:`launch*` 里，
且始终使用参数列表 + 无 shell，中文路径/空格/``&`` 均安全。
"""

from __future__ import annotations

import glob
import os
import shlex
import shutil
import subprocess
import sys
from dataclasses import dataclass, field
from typing import Callable, Iterable, Optional, Sequence

try:  # 仅 Windows 有
    import winreg
except ImportError:  # pragma: no cover - 非 Windows 平台
    winreg = None  # type: ignore

__all__ = [
    "IS_WINDOWS",
    "AppSpec",
    "KNOWN_APPS",
    "LaunchResult",
    "build_command",
    "detect_apps",
    "registry_app_paths",
    "resolve_app_path",
    "spec_from_dict",
    "launch",
    "launch_default",
    "launch_open_as_dialog",
    "launch_reveal",
    "launch_terminal",
    "open_as_command",
    "reveal_command",
    "spec_to_dict",
]

IS_WINDOWS = sys.platform.startswith("win")

_APP_PATHS_KEY = r"SOFTWARE\Microsoft\Windows\CurrentVersion\App Paths"

# 0x08000000 CREATE_NO_WINDOW：避免 .cmd 包装时闪出控制台窗口
_NO_WINDOW = 0x08000000 if IS_WINDOWS else 0


@dataclass(frozen=True)
class AppSpec:
    """一个可用来打开文件的应用。

    ``args`` / ``line_args`` 是参数模板，占位符：``{file}``（含引号）、``{line}``、``{dir}``。
    ``line_args`` 为空表示该应用不支持定位到行（回退 ``args``）。
    """

    name: str
    exe: str = ""  # 用于 PATH / 注册表查找的可执行文件名
    path: str = ""  # 绝对路径（自定义应用或已解析结果）
    args: str = '"{file}"'
    line_args: str = ""
    group: str = "editor"  # editor | other | registered | user
    note: str = ""

    def supports_line(self) -> bool:
        return bool(self.line_args)


@dataclass
class LaunchResult:
    command: list[str] = field(default_factory=list)
    error: Optional[str] = None
    fallback: bool = False

    @property
    def ok(self) -> bool:
        return self.error is None


#: 内置常用应用；顺序即菜单顺序
KNOWN_APPS: tuple[AppSpec, ...] = (
    AppSpec("Visual Studio Code", "Code.exe", line_args='-g "{file}:{line}"', note="code -g file:行"),
    AppSpec("VSCodium", "Codium.exe", line_args='-g "{file}:{line}"'),
    AppSpec("Cursor", "Cursor.exe", line_args='-g "{file}:{line}"'),
    AppSpec("Notepad++", "notepad++.exe", line_args="-n{line} -a {file}", note="-n 定位行"),
    AppSpec("Sublime Text", "subl.exe", line_args='{file}:{line}'),
    AppSpec("gVim", "gvim.exe", line_args='-c {line} {file}'),
    AppSpec("EmEditor", "emeditor.exe", line_args="/l:{line} {file}"),
    AppSpec("Typora", "Typora.exe"),
    AppSpec("IntelliJ IDEA", "idea64.exe", line_args="--line {line} {file}", note="--line 定位行"),
    AppSpec("PyCharm", "pycharm64.exe", line_args="--line {line} {file}"),
    AppSpec("WebStorm", "webstorm64.exe", line_args="--line {line} {file}"),
    AppSpec("Visual Studio", "devenv.exe", line_args='/File {file} /Line {line}'),
    AppSpec("记事本", "notepad.exe", group="other", note="不支持定位行"),
    AppSpec("写字板", "write.exe", group="other"),
    AppSpec("Windows Terminal", "wt.exe", group="other"),
    AppSpec("PowerShell", "powershell.exe", args='-NoExit -Command "Get-Content -LiteralPath \'{file}\'"', group="other"),
    AppSpec("Google Chrome", "chrome.exe", group="other"),
    AppSpec("Microsoft Edge", "msedge.exe", group="other"),
    AppSpec("Firefox", "firefox.exe", group="other"),
    AppSpec("Microsoft Word", "winword.exe", group="other"),
    AppSpec("Microsoft Excel", "excel.exe", group="other"),
    AppSpec("WPS Office", "wps.exe", group="other"),
    AppSpec("Adobe Acrobat", "AcroRd32.exe", group="other"),
    AppSpec("7-Zip 文件管理器", "7zFM.exe", group="other"),
)


# --------------------------------------------------------------------------- #
# 注册表
# --------------------------------------------------------------------------- #
def _clean_exe_value(value: str) -> str:
    """App Paths 默认值可能形如 ``"C:\\a\\b.exe" "%1" %*``，只取 exe 路径。"""
    value = (value or "").strip()
    if not value:
        return ""
    if value.startswith('"'):
        end = value.find('"', 1)
        if end > 0:
            return value[1:end].strip()
        return value.strip('"')
    # 未加引号时，参数一般以 %1 / %* 开头
    for marker in (" %1", " %*", " /"):
        idx = value.find(marker)
        if idx > 0:
            return value[:idx].strip()
    return value


def registry_app_paths() -> dict[str, str]:
    """枚举 ``App Paths`` 注册表项，返回 ``{exe 小写名: 绝对路径}``。非 Windows 返回空表。"""
    found: dict[str, str] = {}
    if winreg is None:
        return found
    for hive in (winreg.HKEY_LOCAL_MACHINE, winreg.HKEY_CURRENT_USER):
        try:
            with winreg.OpenKey(hive, _APP_PATHS_KEY) as root_key:
                sub_count, _value_count, _t = winreg.QueryInfoKey(root_key)
                for i in range(sub_count):
                    try:
                        name = winreg.EnumKey(root_key, i)
                    except OSError:
                        continue
                    try:
                        with winreg.OpenKey(root_key, name) as sub:
                            raw, _ = winreg.QueryValueEx(sub, "")
                    except OSError:
                        continue
                    exe_path = _clean_exe_value(str(raw))
                    if not exe_path:
                        continue
                    key = os.path.basename(name if name.endswith(".exe") else exe_path).lower()
                    if key and key not in found:
                        found[key] = exe_path
        except OSError:
            continue  # 键不存在 / 无权限
    return found


def _common_search_dirs() -> list[str]:
    out: list[str] = []
    for env in ("ProgramFiles", "ProgramFiles(x86)", "ProgramW6432", "LOCALAPPDATA", "ProgramData"):
        v = os.environ.get(env)
        if v:
            out.append(v)
    local = os.environ.get("LOCALAPPDATA")
    if local:
        out.append(os.path.join(local, "Programs"))
    return [d for d in out if os.path.isdir(d)]


def resolve_app_path(
    spec: AppSpec,
    *,
    reg_paths: Optional[dict[str, str]] = None,
    which: Callable[[str], Optional[str]] = shutil.which,
    exists: Callable[[str], bool] = os.path.exists,
    search_dirs: Optional[Sequence[str]] = None,
) -> Optional[str]:
    """解析应用的绝对路径：显式 path → PATH → 注册表 App Paths → 常见安装目录。"""
    if spec.path and exists(spec.path):
        return spec.path
    if not spec.exe:
        return None
    hit = which(spec.exe)
    if hit and exists(hit):
        return hit
    if reg_paths is None:
        reg_paths = registry_app_paths()
    hit = reg_paths.get(spec.exe.lower())
    if hit and exists(hit):
        return hit
    for base in search_dirs if search_dirs is not None else _common_search_dirs():
        for cand in (
            os.path.join(base, spec.exe),
            os.path.join(base, spec.name, spec.exe),
            os.path.join(base, "Microsoft", "Office", spec.exe),
            os.path.join(base, "Microsoft Office", "root", "Office16", spec.exe),
        ):
            if exists(cand):
                return cand
        pattern = os.path.join(base, "*", spec.exe)
        try:
            for g in glob.iglob(pattern):
                if exists(g):
                    return g
        except OSError:
            continue
    return None


def detect_apps(
    *,
    user_apps: Iterable[AppSpec] = (),
    known: Sequence[AppSpec] = KNOWN_APPS,
    with_registry: bool = True,
    registry_limit: int = 40,
) -> list[AppSpec]:
    """返回本机**确实存在**的应用列表（菜单只列可点开的项）。"""
    reg = registry_app_paths() if (with_registry and IS_WINDOWS) else {}
    out: list[AppSpec] = []
    seen: set[str] = set()
    for spec in list(known) + list(user_apps):
        path = resolve_app_path(spec, reg_paths=reg)
        if not path:
            continue
        key = (spec.name.lower(), path.lower())
        if key in seen:
            continue
        seen.add(key)
        out.append(AppSpec(**{**spec.__dict__, "path": path}))
    if with_registry:
        known_exes = {s.exe.lower() for s in out if s.exe}
        extras: list[AppSpec] = []
        for exe_key, path in sorted(reg.items()):
            if exe_key in known_exes or not exe_key.endswith(".exe"):
                continue
            if not os.path.exists(path):
                continue
            base = os.path.basename(path)
            name = base[:-4] if base.lower().endswith(".exe") else base
            if name.lower() in {s.name.lower() for s in out}:
                continue
            extras.append(AppSpec(name=name, exe=base, path=path, group="registered"))
            if len(extras) >= registry_limit:
                break
        out.extend(extras)
    return out


# --------------------------------------------------------------------------- #
# 命令构造
# --------------------------------------------------------------------------- #
_QUOTE_CHARS = ('"', "'")


def _base_app_name(raw: str) -> str:
    """从路径/可执行文件名派生菜单里显示的应用名（去掉 .exe/.cmd/.bat 后缀）。"""
    base = os.path.basename((raw or "").strip()) or "自定义应用"
    if base.lower().endswith((".exe", ".cmd", ".bat")):
        base = base[:-4]
    return base


def _split_template(template: str, mapping: dict[str, str]) -> list[str]:
    """按模板切词，但**路径、行号等实际值不参与切词**。

    先把 ``{file}`` 之类占位符换成不会与引号/空格冲突的记号，切完词再回填。
    如果反过来先填路径再切词，``项目 名.py`` 这种含空格的路径就会被拆成两个参数，
    目标应用拿到的是错误的路径——模板里的引号只是给人看的，真正的保护来自回填时机。
    """
    marks = {"{file}": "\x00F\x00", "{line}": "\x00L\x00", "{dir}": "\x00D\x00"}
    guarded = template
    for placeholder, mark in marks.items():
        guarded = guarded.replace(placeholder, mark)
    try:
        tokens = shlex.split(guarded, posix=False)
    except ValueError:  # 模板引号不配对，退化为按空白切分，绝不抛异常
        tokens = guarded.split()
    out: list[str] = []
    for tok in tokens:
        tok = tok.strip()
        if not tok:
            continue
        if len(tok) >= 2 and tok[0] == tok[-1] and tok[0] in _QUOTE_CHARS:
            tok = tok[1:-1]
        for placeholder, mark in marks.items():
            if mark in tok:
                tok = tok.replace(mark, mapping.get(placeholder[1:-1], ""))
        if tok:
            out.append(tok)
    return out



def build_command(spec: AppSpec, file_path: str, line: Optional[int] = None) -> list[str]:
    """构造完整命令行（含 exe）。``.cmd``/``.bat`` 自动用 ``cmd.exe /d /c`` 包装。"""
    exe = spec.path or spec.exe
    if not exe:
        raise ValueError(f"应用 {spec.name!r} 既没有 path 也没有 exe")
    abspath = os.path.abspath(file_path)
    mapping = {
        "file": abspath,
        "line": str(int(line)) if line else "",
        "dir": os.path.dirname(abspath),
    }
    template = spec.line_args if (line and spec.line_args) else spec.args
    args = _split_template(template, mapping)
    cmd = [exe, *args]
    if exe.lower().endswith((".cmd", ".bat")):
        cmd = ["cmd.exe", "/d", "/c", *cmd]
    return cmd


def open_as_command(file_path: str) -> list[str]:
    """系统"打开方式"对话框（Windows 原生）。"""
    return ["rundll32.exe", "shell32.dll,OpenAs_RunDLL", os.path.abspath(file_path)]


def reveal_command(file_path: str) -> list[str]:
    """在资源管理器中选中该文件。"""
    return ["explorer.exe", f"/select,{os.path.abspath(file_path)}"]


def terminal_command(dir_path: str) -> list[str]:
    return ["cmd.exe", "/K", "cd /D", os.path.abspath(dir_path)]


# --------------------------------------------------------------------------- #
# 启动
# --------------------------------------------------------------------------- #
def _popen(command: Sequence[str]) -> None:
    kwargs = {"cwd": None}
    if IS_WINDOWS:
        kwargs["creationflags"] = _NO_WINDOW
    subprocess.Popen(list(command), **kwargs)  # noqa: S603 - 参数列表，无 shell


def _startfile(file_path: str) -> None:
    os.startfile(os.path.abspath(file_path))  # type: ignore[attr-defined]


def launch(
    spec: AppSpec,
    file_path: str,
    line: Optional[int] = None,
    *,
    popen: Callable[[Sequence[str]], object] = _popen,
    fallback_default: bool = True,
) -> LaunchResult:
    """用指定应用打开文件；失败时可回退到系统默认程序。"""
    try:
        cmd = build_command(spec, file_path, line)
    except (ValueError, OSError) as exc:
        return LaunchResult(error=f"无法构造命令：{exc}")
    try:
        popen(cmd)
        return LaunchResult(command=cmd)
    except OSError as exc:
        result = LaunchResult(command=cmd, error=f"{spec.name} 启动失败：{exc}")
        if fallback_default:
            try:
                launch_default(file_path, popen=popen)
                result.fallback = True
            except OSError:
                pass
        return result


def launch_default(file_path: str, *, popen: Callable[[Sequence[str]], object] = _popen) -> LaunchResult:
    """用系统默认程序打开（``os.startfile``）。"""
    if IS_WINDOWS:
        try:
            os.startfile(os.path.abspath(file_path))  # type: ignore[attr-defined]
            return LaunchResult(command=[f"os.startfile {os.path.abspath(file_path)}"])
        except OSError as exc:
            return LaunchResult(error=f"默认程序打开失败：{exc}")
    opener = "open" if sys.platform == "darwin" else "xdg-open"
    cmd = [opener, os.path.abspath(file_path)]
    popen(cmd)
    return LaunchResult(command=cmd)


def launch_open_as_dialog(file_path: str, *, popen: Callable[[Sequence[str]], object] = _popen) -> LaunchResult:
    cmd = open_as_command(file_path)
    try:
        popen(cmd)
        return LaunchResult(command=cmd)
    except OSError as exc:
        return LaunchResult(command=cmd, error=f"打开系统对话框失败：{exc}")


def launch_reveal(file_path: str, *, popen: Callable[[Sequence[str]], object] = _popen) -> LaunchResult:
    cmd = reveal_command(file_path)
    try:
        popen(cmd)
        return LaunchResult(command=cmd)
    except OSError as exc:
        return LaunchResult(command=cmd, error=str(exc))


def launch_terminal(dir_path: str, *, popen: Callable[[Sequence[str]], object] = _popen) -> LaunchResult:
    cmd = terminal_command(dir_path)
    try:
        popen(cmd)
        return LaunchResult(command=cmd)
    except OSError as exc:
        return LaunchResult(command=cmd, error=str(exc))


def spec_to_dict(spec: AppSpec) -> dict:
    return {
        "name": spec.name,
        "exe": spec.exe,
        "path": spec.path,
        "args": spec.args,
        "line_args": spec.line_args,
        "group": spec.group,
        "note": spec.note,
    }


def spec_from_dict(data: dict) -> AppSpec:
    allowed = {"name", "exe", "path", "args", "line_args", "group", "note"}
    clean = {k: v for k, v in (data or {}).items() if k in allowed and isinstance(v, str)}
    if not clean.get("name"):
        clean["name"] = _base_app_name(clean.get("path") or clean.get("exe"))
    clean.setdefault("group", "user")
    return AppSpec(**clean)

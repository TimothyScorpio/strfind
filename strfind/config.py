"""配置持久化：``%APPDATA%\\StrFind\\config.json``（原子写 + 容错读）。

存：最近目录、最近搜索词、搜索选项、上下文行数、窗口几何、自定义"打开方式"应用。
读取时任何损坏（非法 JSON / 类型错乱）都回退到默认值并备份原文件，绝不让程序启动失败。
"""

from __future__ import annotations

import copy
import json
import os
import sys
import tempfile
from pathlib import Path
from typing import Any, Iterable, Optional

__all__ = ["Config", "config_path", "DEFAULTS"]

APP_NAME = "StrFind"
VERSION = 1

DEFAULTS: dict[str, Any] = {
    "version": VERSION,
    "recent_dirs": [],
    "recent_queries": [],
    "options": {
        "case_sensitive": False,
        "whole_word": False,
        "use_regex": False,
        "context_before": 10,
        "context_after": 10,
        "include": "",
        "exclude": "",
        "recursive": True,
        "skip_binary": True,
        "max_file_mb": 10.0,
        "max_files": 0,
    },
    "window": {"width": 1280, "height": 800, "x": None, "y": None, "maximized": False},
    "user_apps": [],  # [{name, exe, path, args, line_args, group}]
    "last_app": "",  # 上次用来打开文件的应用名
    "cache_capacity": 8,
    "language": "zh-CN",  # native GUI language; kept so native saves don't lose it
}


def config_path() -> Path:
    """配置文件路径；``STRFIND_CONFIG`` 环境变量可覆盖（测试用）。"""
    env = os.environ.get("STRFIND_CONFIG")
    if env:
        return Path(env).expanduser()
    base = os.environ.get("APPDATA") or os.environ.get("XDG_CONFIG_HOME") or str(Path.home() / ".config")
    return Path(base) / APP_NAME / "config.json"


def _host_dir() -> Path:
    """"程序所在目录"：源码运行时是项目根，打包后是 exe（或 .pyz）所在目录。

    打包后 ``__file__`` 指向临时解包目录（onefile）或 zip 内部（.pyz），拿它当程序目录会把
    配置写进临时文件夹——用户既找不到也带不走自己的设置。
    """
    if getattr(sys, "frozen", False):                       # PyInstaller 等
        return Path(sys.executable).resolve().parent
    argv0 = sys.argv[0] if sys.argv and sys.argv[0] else ""
    if argv0.endswith((".pyz", ".zip", ".exe")):            # zipapp / 直接跑 exe
        cand = Path(argv0).resolve()
        if cand.is_file():
            return cand.parent
    return Path(__file__).resolve().parent.parent           # 项目根



def candidate_paths() -> list[Path]:
    """配置文件的候选位置，按优先级从高到低。

    默认位置 `%APPDATA%\\StrFind\\config.json` 并不是总能写：企业机器的 AppData 可能被
    OneDrive 重定向、被组策略设成只读，或在受限沙箱/低权限账户下直接 拒绝访问。
    存不下配置不该让整个搜索流程崩掉，所以这里给出回退链：
    `%APPDATA%` → `%LOCALAPPDATA%` → XDG → 程序目录旁的 `.strfind/` → 系统临时目录。
    """
    out: list[Path] = [config_path()]
    local = os.environ.get("LOCALAPPDATA")
    if local:
        out.append(Path(local) / APP_NAME / "config.json")
    xdg = os.environ.get("XDG_CONFIG_HOME")
    out.append(Path(xdg) / APP_NAME.lower() / "config.json"
               if xdg else Path.home() / ".config" / APP_NAME.lower() / "config.json")
    out.append(_host_dir() / ".strfind" / "config.json")
    out.append(Path(tempfile.gettempdir()) / APP_NAME / "config.json")
    seen: set[str] = set()
    uniq: list[Path] = []
    for cand in out:
        key = str(cand).lower()
        if key not in seen:
            seen.add(key)
            uniq.append(cand)
    return uniq



def _coerce(default: Any, value: Any) -> Any:
    """只接受与默认值同类型的用户数据，类型不符则保留默认值。"""
    if isinstance(default, bool):
        return value if isinstance(value, bool) else default
    if isinstance(default, (int, float)):
        if isinstance(value, bool) or not isinstance(value, (int, float)):
            return default
        return value
    if isinstance(default, str):
        return value if isinstance(value, str) else default
    if isinstance(default, list):
        if not isinstance(value, list):
            return default
        return [v for v in value if isinstance(v, (str, dict))]
    if isinstance(default, dict):
        return _merge(default, value) if isinstance(value, dict) else default
    return default


def _merge(base: dict, got: Any) -> dict:
    """以 DEFAULTS 为骨架吸收用户数据：只认已知键，类型不符则忽略。"""
    out = copy.deepcopy(base)
    if not isinstance(got, dict):
        return out
    for key, default in base.items():
        if key in got:
            out[key] = _coerce(default, got[key])
    return out


class Config:
    """配置读写门面。"""

    def __init__(self, path: str | os.PathLike[str] | None = None) -> None:
        #: 用户显式指定的路径（测试/STRFIND_CONFIG）：不做回退，就地读写
        self.explicit = path is not None
        self.path = Path(path) if path else config_path()
        self.data: dict[str, Any] = copy.deepcopy(DEFAULTS)
        self.loaded_from: Optional[Path] = None
        self.broken_backup: Optional[Path] = None
        #: 最近一次保存失败的原因；None 表示没有需要提醒用户的问题
        self.save_error: Optional[str] = None
        #: 回退到备用位置时的一次性说明（默认位置不可写）
        self.fallback_note: Optional[str] = None
        self._load_error: Optional[str] = None

    @property
    def load_error(self) -> Optional[str]:
        return self._load_error

    # ------------------------------------------------------------------ #
    def load(self) -> "Config":
        """读取配置；用默认位置时会在各候选位置里找已经存在的那一份。

        （上一次可能因为 `%APPDATA%` 不可写而存到了备用位置，这次要能读回来。）
        """
        target = self.path
        if not self.explicit:
            for cand in candidate_paths():
                if cand.is_file():
                    target = cand
                    break
        self.path = target
        if not target.is_file():
            return self
        try:
            raw = json.loads(target.read_text(encoding="utf-8"))
        except (OSError, ValueError) as exc:
            try:
                backup = target.with_suffix(f".broken.{os.getpid()}.json")
                target.replace(backup)
                self.broken_backup = backup
            except OSError:
                pass
            self._load_error = f"配置文件损坏，已备份并使用默认值：{exc}"
            return self
        self.data = _merge(DEFAULTS, raw)
        self.loaded_from = target
        return self

    def save(self) -> Optional[Path]:
        """写入配置，**永不抛异常**。

        之前这里直接 mkdir + 写文件，`%APPDATA%` 不可写时 PermissionError 会一路冒到
        Tk 的回调里，用户看到 "Exception in Tkinter callback" 的长串 traceback，
        而实际影响只是"设置存不下来"。现在写不进当前位置就依次换候选位置；
        全写不进只记 `save_error`，返回 None。成功则返回实际写入的路径。
        """
        self.save_error = None
        self.fallback_note = None
        primary = self.path
        targets = [primary]
        if not self.explicit:
            targets += [c for c in candidate_paths()
                        if str(c).lower() != str(primary).lower()]
        last_error = ""
        for target in targets:
            try:
                target.parent.mkdir(parents=True, exist_ok=True)
                tmp = target.with_name(target.name + f".tmp{os.getpid()}")
                tmp.write_text(json.dumps(self.data, ensure_ascii=False, indent=2),
                               encoding="utf-8")
                os.replace(tmp, target)
            except OSError as exc:
                last_error = f"{target}（{exc.strerror or exc}）"
                continue
            self.path = target
            if not self.explicit and str(target).lower() != str(primary).lower():
                self.fallback_note = (
                    f"配置已保存到备用位置 {target}（默认位置 {primary.parent} 不可写）"
                )
            return target
        self.save_error = f"配置无法保存：{last_error}"
        return None



    # ------------------------------------------------------------------ #
    def get(self, key: str, default: Any = None) -> Any:
        return self.data.get(key, default)

    def set(self, key: str, value: Any) -> None:
        self.data[key] = value

    @property
    def options(self) -> dict[str, Any]:
        return self.data["options"]

    def update_options(self, **kwargs: Any) -> None:
        for k, v in kwargs.items():
            if k in self.data["options"]:
                self.data["options"][k] = v

    def add_recent(self, key: str, value: str, limit: int = 10) -> None:
        value = (value or "").strip()
        if not value:
            return
        items = [v for v in self.data.get(key, []) if isinstance(v, str)]
        low = value.lower()
        items = [v for v in items if v.lower() != low]
        items.insert(0, value)
        self.data[key] = items[: max(1, limit)]

    # --- 自定义打开方式应用 --- #
    def user_apps(self) -> list[dict[str, Any]]:
        return [a for a in self.data.get("user_apps", []) if isinstance(a, dict)]

    def add_user_app(self, app: dict[str, Any], limit: int = 20) -> bool:
        from .opener import spec_to_dict  # 局部导入避免循环

        spec = spec_to_dict(_as_spec(app))
        items = self.user_apps()
        key = (spec["name"].lower(), spec["path"].lower() or spec["exe"].lower())
        for existing in items:
            ex = _as_spec(existing)
            ex_spec = spec_to_dict(ex)
            if (ex_spec["name"].lower(), ex_spec["path"].lower() or ex_spec["exe"].lower()) == key:
                return False
        items.append(spec)
        self.data["user_apps"] = items[-limit:]
        return True

    def remove_user_app(self, name: str) -> bool:
        items = self.user_apps()
        kept = [a for a in items if _as_spec(a).name.lower() != name.lower()]
        if len(kept) == len(items):
            return False
        self.data["user_apps"] = kept
        return True

    def window(self) -> dict[str, Any]:
        return self.data["window"]

    def set_window(self, **kwargs: Any) -> None:
        for k, v in kwargs.items():
            if k in self.data["window"]:
                self.data["window"][k] = v


def _as_spec(app):
    from .opener import AppSpec, spec_from_dict

    return app if isinstance(app, AppSpec) else spec_from_dict(app)

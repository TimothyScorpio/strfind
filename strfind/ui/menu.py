"""右键菜单 (R5)：先用**纯函数**算出菜单结构，再交给 Tk 渲染。

拆成两层的原因：菜单结构是这块功能的核心逻辑（哪些应用可见、什么时候出现"定位到行"），
用纯函数就能单元测试，不需要真的创建 Tk 窗口。
"""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import Any, Callable, Iterable, Optional, Sequence

from ..opener import AppSpec

__all__ = ["MenuContext", "PlanItem", "build_menu_plan", "flatten_plan", "attach_plan"]

#: 动作标识 → 由主窗口实现的处理函数
ACTION_OPEN_SPEC = "open_spec"
ACTION_OPEN_DEFAULT = "open_default"
ACTION_OPEN_AS = "open_as"
ACTION_LOCATE = "locate"
ACTION_REVEAL = "reveal"
ACTION_COPY_PATH = "copy_path"
ACTION_COPY_NAME = "copy_name"
ACTION_COPY_LINE = "copy_line"
ACTION_COPY_ALL = "copy_all"
ACTION_TERMINAL = "terminal"
ACTION_ADD_APP = "add_app"
ACTION_REMOVE_APP = "remove_app"
ACTION_COPY_RESULT = "copy_result"

MENU_OPEN_WITH = "打开方式"
MENU_MORE_APPS = "更多已注册应用"


@dataclass
class MenuContext:
    """右键命中的目标。"""

    path: str
    line: Optional[int] = None  # 命中的行号（预览/匹配列表右键时有值）
    display: str = ""  # 列表里显示的名字
    occurrences: Optional[int] = None  # 该文件匹配数（用于标题）
    encoding: str = ""


@dataclass
class PlanItem:
    kind: str  # item | sep | submenu
    label: str = ""
    action: str = ""
    payload: Any = None
    accelerator: str = ""
    enabled: bool = True
    items: list["PlanItem"] = field(default_factory=list)


def _app_item(spec: AppSpec, ctx: MenuContext) -> PlanItem:
    can_locate = bool(spec.supports_line() and ctx.line)
    return PlanItem(
        kind="item",
        label=spec.name,
        action=ACTION_OPEN_SPEC,
        payload=spec,
        accelerator="定位到行" if can_locate else (spec.note or ""),
    )


def build_menu_plan(
    ctx: MenuContext,
    apps: Sequence[AppSpec],
    *,
    last_app: str = "",
    registered_in_submenu: bool = True,
    registered_limit: int = 30,
) -> list[PlanItem]:
    """生成右键菜单结构。"""
    user = [a for a in apps if a.group == "user"]
    editors = [a for a in apps if a.group == "editor"]
    others = [a for a in apps if a.group == "other"]
    registered = [a for a in apps if a.group == "registered"][:registered_limit]

    open_items: list[PlanItem] = []
    for spec in user:
        open_items.append(_app_item(spec, ctx))
    if user:
        open_items.append(PlanItem(kind="sep"))
    for spec in editors:
        open_items.append(_app_item(spec, ctx))
    if others:
        open_items.append(PlanItem(kind="sep"))
        for spec in others:
            open_items.append(_app_item(spec, ctx))
    if last_app and any(s.name == last_app for s in apps):
        open_items.insert(0, PlanItem(kind="item", label=f"上次使用：{last_app}", action=ACTION_OPEN_SPEC,
                                      payload=next(s for s in apps if s.name == last_app), accelerator="最近使用"))
    if registered and registered_in_submenu:
        open_items.append(PlanItem(kind="sep"))
        open_items.append(
            PlanItem(
                kind="submenu",
                label=f"{MENU_MORE_APPS} ({len(registered)})",
                items=[_app_item(spec, ctx) for spec in registered],
            )
        )
    elif registered:
        open_items.append(PlanItem(kind="sep"))
        for spec in registered:
            open_items.append(_app_item(spec, ctx))

    open_items.append(PlanItem(kind="sep"))
    open_items.append(PlanItem(kind="item", label="选择其他应用…（系统对话框）", action=ACTION_OPEN_AS))
    open_items.append(PlanItem(kind="item", label="添加自定义应用…", action=ACTION_ADD_APP))
    if user:
        open_items.append(
            PlanItem(
                kind="submenu",
                label="移除自定义应用",
                items=[
                    PlanItem(kind="item", label=spec.name, action=ACTION_REMOVE_APP, payload=spec.name)
                    for spec in user
                ],
            )
        )
    has_app = bool(user or editors or others or registered)
    if not has_app:
        open_items.insert(
            0,
            PlanItem(
                kind="item",
                label="（未发现已安装应用，可在下方选择其他应用）",
                enabled=False,
            )
        )

    plan: list[PlanItem] = [
        PlanItem(kind="item", label=ctx.display or ctx.path, enabled=False),
        PlanItem(
            kind="item",
            label=f"匹配 {ctx.occurrences} 处" if ctx.occurrences else "（无匹配计数）",
            enabled=False,
        ),
        PlanItem(kind="sep"),
        PlanItem(kind="submenu", label=MENU_OPEN_WITH, items=open_items),
        PlanItem(kind="item", label="用默认程序打开", action=ACTION_OPEN_DEFAULT, accelerator="Enter"),
    ]
    if ctx.line:
        plan.append(
            PlanItem(kind="item", label=f"打开并定位到第 {ctx.line} 行", action=ACTION_LOCATE, accelerator="Ctrl+Enter")
        )
    plan += [
        PlanItem(kind="sep"),
        PlanItem(kind="item", label="复制文件路径", action=ACTION_COPY_PATH, accelerator="Ctrl+Shift+C"),
        PlanItem(kind="item", label="复制文件名", action=ACTION_COPY_NAME),
    ]
    if ctx.line:
        plan.append(PlanItem(kind="item", label=f"复制第 {ctx.line} 行文本", action=ACTION_COPY_LINE))
    if ctx.occurrences:
        plan.append(PlanItem(kind="item", label="复制本文件全部匹配结果", action=ACTION_COPY_ALL))
    plan += [
        PlanItem(kind="sep"),
        PlanItem(kind="item", label="在资源管理器中显示", action=ACTION_REVEAL, accelerator="Ctrl+Alt+E"),
        PlanItem(kind="item", label="在此目录打开终端", action=ACTION_TERMINAL),
    ]
    return plan


def flatten_plan(plan: Iterable[PlanItem], prefix: tuple[str, ...] = ()) -> list[tuple[tuple[str, ...], PlanItem]]:
    """把菜单树拍平为 ``[(路径, 项)]``，供测试断言与调试。"""
    out: list[tuple[tuple[str, ...], PlanItem]] = []
    for item in plan:
        if item.kind == "sep":
            continue
        path = prefix + (item.label,)
        out.append((path, item))
        if item.kind == "submenu":
            out.extend(flatten_plan(item.items, path))
    return out


def attach_plan(menu, plan: Sequence[PlanItem], handler: Callable[[str, Any], None]) -> None:
    """把菜单结构渲染进 ``tk.Menu``（递归处理子菜单）。"""
    import tkinter as tk  # 局部导入：菜单结构计算本身不依赖 Tk

    for item in plan:
        if item.kind == "sep":
            menu.add_separator()
        elif item.kind == "submenu":
            sub = tk.Menu(menu, tearoff=0)
            menu.add_cascade(label=item.label, menu=sub)
            attach_plan(sub, item.items, handler)
        else:
            menu.add_command(
                label=item.label,
                accelerator=item.accelerator,
                state=("normal" if item.enabled else "disabled"),
                command=(lambda a=item.action, p=item.payload: handler(a, p)) if item.action else None,
            )

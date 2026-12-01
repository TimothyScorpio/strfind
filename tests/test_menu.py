"""右键菜单结构测试 (R5)：纯函数层，无需创建窗口即可断言菜单内容。"""

from __future__ import annotations

import unittest

from strfind.opener import AppSpec
from strfind.ui.menu import (
    ACTION_ADD_APP,
    ACTION_COPY_LINE,
    ACTION_LOCATE,
    ACTION_OPEN_AS,
    ACTION_OPEN_DEFAULT,
    ACTION_OPEN_SPEC,
    ACTION_REMOVE_APP,
    MENU_MORE_APPS,
    MENU_OPEN_WITH,
    MenuContext,
    build_menu_plan,
    flatten_plan,
)

EDITOR = AppSpec("Visual Studio Code", "Code.exe", path=r"C:\v\Code.exe", line_args='-g "{file}:{line}"')
NOTEPAD = AppSpec("记事本", "notepad.exe", group="other")
USER = AppSpec("我的编辑器", path=r"C:\me\ed.exe", group="user")
REG = [AppSpec(f"Reg{i}", f"reg{i}.exe", group="registered") for i in range(3)]


def labels(plan):
    """菜单里出现的所有文字（子菜单项用其自身标签，不含父级路径）。"""
    return [path[-1] for path, _item in flatten_plan(plan)]


def paths_by_action(plan, action):
    return [path for path, item in flatten_plan(plan) if item.action == action]


class MenuPlanTest(unittest.TestCase):
    def test_open_with_submenu_lists_apps(self):
        plan = build_menu_plan(MenuContext(path=r"C:\a.py", line=5, occurrences=3), [EDITOR, NOTEPAD])
        self.assertIn(MENU_OPEN_WITH, labels(plan))
        open_with = next(item for item in plan if item.label == MENU_OPEN_WITH)
        names = [i.label for i in open_with.items if i.kind == "item"]
        self.assertIn("Visual Studio Code", names)
        self.assertIn("记事本", names)

    def test_select_other_app_and_add_custom_always_present(self):
        plan = build_menu_plan(MenuContext(path=r"C:\a.py"), [])
        actions = [item.action for _p, item in flatten_plan(plan)]
        self.assertIn(ACTION_OPEN_AS, actions)
        self.assertIn(ACTION_ADD_APP, actions)
        self.assertIn("选择其他应用…（系统对话框）", labels(plan))

    def test_line_dependent_items(self):
        without = build_menu_plan(MenuContext(path=r"C:\a.py"), [EDITOR])
        with_line = build_menu_plan(MenuContext(path=r"C:\a.py", line=42), [EDITOR])
        self.assertNotIn(ACTION_COPY_LINE, [i.action for _p, i in flatten_plan(without)])
        self.assertNotIn(ACTION_LOCATE, [i.action for _p, i in flatten_plan(without)])
        actions = [i.action for _p, i in flatten_plan(with_line)]
        self.assertIn(ACTION_COPY_LINE, actions)
        self.assertIn(ACTION_LOCATE, actions)
        self.assertTrue(any("第 42 行" in label for label in labels(with_line)))

    def test_line_placeholder_hint_only_for_capable_apps(self):
        plan = build_menu_plan(MenuContext(path=r"C:\a.py", line=8), [EDITOR, NOTEPAD])
        open_with = next(i for i in plan if i.label == MENU_OPEN_WITH)
        by_name = {i.label: i for i in open_with.items if i.kind == "item"}
        self.assertEqual(by_name["Visual Studio Code"].accelerator, "定位到行")
        self.assertNotEqual(by_name["记事本"].accelerator, "定位到行")

    def test_user_apps_on_top_and_removable(self):
        plan = build_menu_plan(MenuContext(path=r"C:\a.py"), [EDITOR, USER])
        open_with = next(i for i in plan if i.label == MENU_OPEN_WITH)
        items = [i for i in open_with.items if i.kind == "item"]
        self.assertEqual(items[0].label, "我的编辑器")
        self.assertIn("移除自定义应用", labels(plan))
        self.assertIn(ACTION_REMOVE_APP, [i.action for _p, i in flatten_plan(plan)])

    def test_last_app_pinned_first(self):
        plan = build_menu_plan(MenuContext(path=r"C:\a.py"), [EDITOR, NOTEPAD], last_app="Visual Studio Code")
        open_with = next(i for i in plan if i.label == MENU_OPEN_WITH)
        first = next(i for i in open_with.items if i.kind == "item")
        self.assertIn("上次使用", first.label)
        self.assertIs(first.payload, EDITOR)

    def test_registered_apps_collapse_into_submenu_with_count(self):
        plan = build_menu_plan(MenuContext(path=r"C:\a.py"), [EDITOR] + REG)
        labels_ = labels(plan)
        self.assertIn(f"{MENU_MORE_APPS} (3)", labels_)
        self.assertTrue(any("Reg1" in l for l in labels_))

    def test_registered_limit(self):
        many = [AppSpec(f"R{i}", f"r{i}.exe", group="registered") for i in range(40)]
        plan = build_menu_plan(MenuContext(path=r"C:\a.py"), many, registered_limit=5)
        open_with = next(i for i in plan if i.label == MENU_OPEN_WITH)
        sub = next(i for i in open_with.items if i.kind == "submenu")
        self.assertEqual(len([i for i in sub.items if i.kind == "item"]), 5)

    def test_empty_app_list_still_usable(self):
        plan = build_menu_plan(MenuContext(path=r"C:\a.py"), [])
        open_with = next(i for i in plan if i.label == MENU_OPEN_WITH)
        items = [i for i in open_with.items if i.kind == "item"]
        self.assertTrue(any("未发现已安装应用" in i.label for i in items))
        self.assertFalse(any(i.enabled for i in items if "未发现已安装应用" in i.label))
        actions = [i.action for _p, i in flatten_plan(plan)]
        self.assertIn(ACTION_OPEN_DEFAULT, actions)

    def test_header_and_copy_path_present(self):
        plan = build_menu_plan(
            MenuContext(path=r"C:\dir\a.py", line=1, occurrences=7, display="a.py"), [EDITOR]
        )
        flat = labels(plan)
        self.assertEqual(flat[0], "a.py")
        self.assertIn("匹配 7 处", flat)
        self.assertIn("复制文件路径", flat)
        self.assertIn("在资源管理器中显示", flat)
        self.assertIn("在此目录打开终端", flat)

    def test_all_items_have_action_or_are_disabled_headers(self):
        plan = build_menu_plan(MenuContext(path=r"C:\a.py", line=3, occurrences=2), [EDITOR, USER] + REG)
        for path, item in flatten_plan(plan):
            if item.kind == "submenu":
                continue
            if not item.enabled:
                continue
            self.assertTrue(item.action, f"可点击项缺少动作：{path}")


if __name__ == "__main__":
    unittest.main()

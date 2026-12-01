""""打开方式" 测试 (R5)：命令模板、应用发现、系统对话框命令、失败回退。

全部使用注入的 ``which``/``exists``/注册表桩与假的 ``popen``，**不会真的启动任何程序**。
"""

from __future__ import annotations

import os
import unittest

from strfind import opener
from strfind.opener import (
    AppSpec,
    LaunchResult,
    build_command,
    detect_apps,
    launch,
    launch_default,
    launch_open_as_dialog,
    launch_reveal,
    open_as_command,
    registry_app_paths,
    reveal_command,
    resolve_app_path,
    spec_from_dict,
    spec_to_dict,
)


class BuildCommandTest(unittest.TestCase):
    def test_plain_file_argument_is_absolute_and_unquoted(self):
        spec = AppSpec("Fake", "fake.exe", path=r"C:\tools\fake.exe")
        cmd = build_command(spec, r"C:\work\my file.txt")
        self.assertEqual(cmd, [r"C:\tools\fake.exe", os.path.abspath(r"C:\work\my file.txt")])

    def test_line_args_template(self):
        spec = AppSpec(
            "Npp",
            "notepad++.exe",
            path=r"C:\Program Files\Notepad++\notepad++.exe",
            line_args="-n{line} -a {file}",
        )
        cmd = build_command(spec, r"C:\proj\a.py", 42)
        self.assertEqual(cmd[1:3], ["-n42", "-a"])
        self.assertEqual(cmd[0], spec.path)
        self.assertTrue(cmd[3].endswith("a.py"))

    def test_code_style_line_argument_inside_one_token(self):
        spec = AppSpec("Code", "Code.exe", path=r"C:\VsCode\Code.exe", line_args='-g "{file}:{line}"')
        cmd = build_command(spec, r"C:\proj\a.py", 7)
        self.assertEqual(cmd[1], "-g")
        self.assertEqual(cmd[2], os.path.abspath(r"C:\proj\a.py") + ":7")

    def test_line_none_uses_args_template(self):
        spec = AppSpec("Code", "Code.exe", path=r"C:\VsCode\Code.exe", line_args='-g "{file}:{line}"')
        cmd = build_command(spec, r"C:\proj\a.py", None)
        self.assertEqual(cmd, [r"C:\VsCode\Code.exe", os.path.abspath(r"C:\proj\a.py")])

    def test_unsupported_line_app_falls_back_to_args(self):
        spec = AppSpec("Notepad", "notepad.exe", path=r"C:\Windows\notepad.exe")
        self.assertFalse(spec.supports_line())
        cmd = build_command(spec, r"C:\proj\a.py", 99)
        self.assertEqual(len(cmd), 2)

    def test_cmd_wrapper_is_added_for_batch_files(self):
        spec = AppSpec("Code", "code", path=r"C:\VsCode\bin\code.cmd")
        cmd = build_command(spec, r"C:\a.py", 3)
        self.assertEqual(cmd[:3], ["cmd.exe", "/d", "/c"])
        self.assertEqual(cmd[3], r"C:\VsCode\bin\code.cmd")

    def test_shell_metacharacters_stay_in_one_argument(self):
        spec = AppSpec("Fake", "fake.exe", path=r"C:\t\fake.exe")
        tricky = r'C:\tmp\weird & "quote" $name.txt'
        cmd = build_command(spec, tricky)
        self.assertEqual(len(cmd), 2)
        self.assertEqual(cmd[1], os.path.abspath(tricky))

    def test_dir_placeholder(self):
        spec = AppSpec("Fake", "fake.exe", path=r"C:\t\fake.exe", args='"{dir}" "{file}"')
        cmd = build_command(spec, r"C:\proj\a.py")
        self.assertEqual(cmd[1], os.path.dirname(os.path.abspath(r"C:\proj\a.py")))

    def test_broken_template_does_not_crash(self):
        spec = AppSpec("Fake", "fake.exe", path=r"C:\t\fake.exe", args='"{file}')
        cmd = build_command(spec, r"C:\a.py")
        self.assertEqual(cmd[0], r"C:\t\fake.exe")
        self.assertGreaterEqual(len(cmd), 2)

    def test_missing_exe_raises_value_error(self):
        with self.assertRaises(ValueError):
            build_command(AppSpec("Ghost"), r"C:\a.py")


class SystemCommandTest(unittest.TestCase):
    def test_open_as_dialog_command(self):
        cmd = open_as_command(r"C:\a\b.txt")
        self.assertEqual(cmd[:2], ["rundll32.exe", "shell32.dll,OpenAs_RunDLL"])
        self.assertTrue(cmd[2].endswith("b.txt"))

    def test_reveal_command(self):
        cmd = reveal_command(r"C:\a\b.txt")
        self.assertEqual(cmd[0], "explorer.exe")
        self.assertTrue(cmd[1].startswith("/select,"))

    def test_terminal_command(self):
        cmd = opener.terminal_command(r"C:\a")
        self.assertEqual(cmd[:2], ["cmd.exe", "/K"])


class ResolveTest(unittest.TestCase):
    SPEC = AppSpec("Editor", "editor.exe")

    def test_explicit_path_first(self):
        got = resolve_app_path(
            AppSpec("Editor", "editor.exe", path=r"C:\x\editor.exe"),
            reg_paths={},
            which=lambda _n: r"C:\other\editor.exe",
            exists=lambda p: p in {r"C:\x\editor.exe", r"C:\other\editor.exe"},
            search_dirs=[],
        )
        self.assertEqual(got, r"C:\x\editor.exe")

    def test_path_lookup_second(self):
        got = resolve_app_path(
            self.SPEC,
            reg_paths={"editor.exe": r"C:\reg\editor.exe"},
            which=lambda _n: r"C:\path\editor.exe",
            exists=lambda p: True,
            search_dirs=[],
        )
        self.assertEqual(got, r"C:\path\editor.exe")

    def test_registry_third(self):
        got = resolve_app_path(
            self.SPEC,
            reg_paths={"editor.exe": r"C:\reg\editor.exe"},
            which=lambda _n: None,
            exists=lambda p: p == r"C:\reg\editor.exe",
            search_dirs=[],
        )
        self.assertEqual(got, r"C:\reg\editor.exe")

    def test_common_dirs_last(self):
        got = resolve_app_path(
            self.SPEC,
            reg_paths={},
            which=lambda _n: None,
            exists=lambda p: p == os.path.join(r"C:\Programs", "editor.exe"),
            search_dirs=[r"C:\Programs"],
        )
        self.assertEqual(got, os.path.join(r"C:\Programs", "editor.exe"))

    def test_not_installed_returns_none(self):
        self.assertIsNone(resolve_app_path(self.SPEC, reg_paths={}, which=lambda _n: None,
                                          exists=lambda _p: False, search_dirs=[]))

    def test_clean_exe_value_strips_placeholders(self):
        self.assertEqual(opener._clean_exe_value('"C:\\a\\b.exe" "%1" %*'), r"C:\a\b.exe")
        self.assertEqual(opener._clean_exe_value("C:\\a\\b.exe"), r"C:\a\b.exe")
        self.assertEqual(opener._clean_exe_value(""), "")

    def test_registry_app_paths_on_non_windows_is_empty(self):
        if opener.winreg is None:  # pragma: no cover
            self.assertEqual(registry_app_paths(), {})
        else:
            found = registry_app_paths()
            self.assertIsInstance(found, dict)
            self.assertTrue(all(k for k in found))
            self.assertTrue(all(isinstance(v, str) and v for v in found.values()))
            if found:  # 真机注册表里也有非 .exe 项，只要求存在 .exe 类条目
                self.assertGreater(sum(1 for k in found if k.endswith(".exe")), 0)


class DetectAppsTest(unittest.TestCase):
    def setUp(self):
        self._orig = opener.resolve_app_path
        bin_dir = "C:" + os.sep + "bin" + os.sep  # join("C:") 会丢掉分隔符
        installed = {bin_dir + "Code.exe", bin_dir + "custom.exe"}

        def fake_resolve(spec, **_kw):
            cand = spec.path or bin_dir + spec.exe
            return cand if cand in installed else None

        opener.resolve_app_path = fake_resolve

    def tearDown(self):
        opener.resolve_app_path = self._orig

    def test_only_installed_apps_are_listed(self):
        apps = detect_apps(
            known=[
                AppSpec("Visual Studio Code", "Code.exe"),
                AppSpec("Not There", "missing.exe"),
            ],
            user_apps=[AppSpec("我的编辑器", "custom.exe", path=r"C:\bin\custom.exe")],
            with_registry=False,
        )
        names = [a.name for a in apps]
        self.assertIn("Visual Studio Code", names)
        self.assertIn("我的编辑器", names)
        self.assertNotIn("Not There", names)

    def test_resolved_paths_are_filled_in(self):
        apps = detect_apps(known=[AppSpec("Visual Studio Code", "Code.exe")], with_registry=False)
        self.assertEqual(apps[0].path, r"C:\bin\Code.exe")


class LaunchTest(unittest.TestCase):
    def setUp(self):
        self.calls = []

        def fake_popen(cmd, *a, **kw):
            self.calls.append(list(cmd))
            return object()

        self.popen = fake_popen

    def test_launch_passes_line_only_for_capable_apps(self):
        spec = AppSpec("Npp", "npp.exe", path=r"C:\bin\npp.exe", line_args="-n{line} {file}")
        res = launch(spec, r"C:\a.py", 12, popen=self.popen)
        self.assertTrue(res.ok)
        self.assertIn("-n12", self.calls[0])

    def test_launch_without_line(self):
        spec = AppSpec("Npp", "npp.exe", path=r"C:\bin\npp.exe", line_args="-n{line} {file}")
        launch(spec, r"C:\a.py", None, popen=self.popen)
        self.assertEqual(len(self.calls[0]), 2)

    def test_launch_failure_falls_back_to_default(self):
        calls = []

        def boom_popen(cmd):
            calls.append(list(cmd))
            if len(calls) == 1:
                raise OSError(2, "应用不存在")
            return object()

        orig_default = opener.launch_default
        opener.launch_default = lambda path, *, popen=None: LaunchResult(command=["fake-default", path])
        try:
            res = launch(AppSpec("Ghost", "ghost.exe", path=r"C:\nope.exe"),
                         r"C:\a.py", popen=boom_popen)
        finally:
            opener.launch_default = orig_default
        self.assertFalse(res.ok)
        self.assertTrue(res.fallback, "启动失败应回退到默认程序")

    def test_launch_no_fallback_when_disabled(self):
        def boom(cmd):
            raise OSError(2, "boom")

        res = launch(AppSpec("Ghost", "ghost.exe", path=r"C:\nope.exe"), r"C:\a.py",
                     popen=boom, fallback_default=False)
        self.assertFalse(res.ok)
        self.assertFalse(res.fallback)

    def test_open_as_dialog_launch(self):
        res = launch_open_as_dialog(r"C:\a.py", popen=self.popen)
        self.assertTrue(res.ok)
        self.assertEqual(self.calls[0][:2], ["rundll32.exe", "shell32.dll,OpenAs_RunDLL"])

    def test_reveal_launch(self):
        res = launch_reveal(r"C:\a.py", popen=self.popen)
        self.assertTrue(res.ok)
        self.assertEqual(self.calls[0][0], "explorer.exe")

    def test_launch_rejects_spec_without_target(self):
        res = launch(AppSpec("Ghost"), r"C:\a.py", popen=self.popen)
        self.assertFalse(res.ok)
        self.assertEqual(self.calls, [])


class SpecSerializationTest(unittest.TestCase):
    def test_roundtrip(self):
        spec = AppSpec("我的编辑器", "ed.exe", path=r"C:\e\ed.exe", line_args="-l{line} {file}", group="user")
        data = spec_to_dict(spec)
        back = spec_from_dict(data)
        self.assertEqual(back, spec)

    def test_from_dict_ignores_unknown_keys_and_derives_name(self):
        spec = spec_from_dict({"path": r"C:\tools\myeditor.exe", "evil": lambda: 1, "group": "user"})
        self.assertEqual(spec.name, "myeditor")
        self.assertEqual(spec.group, "user")
        self.assertFalse(hasattr(spec, "evil"))

    def test_known_apps_have_valid_templates(self):
        for spec in opener.KNOWN_APPS:
            cmd = build_command(AppSpec(**{**spec.__dict__, "path": os.path.join("C:", "bin") + os.sep + (spec.exe or "x.exe")}),
                                r"C:\tmp\文件 名.py", 5)
            self.assertGreaterEqual(len(cmd), 2, spec.name)
            self.assertTrue(any("文件 名.py" in tok for tok in cmd), spec.name)


if __name__ == "__main__":
    unittest.main()

"""配置读写测试：默认值、往返、容错、最近列表、自定义应用。"""

from __future__ import annotations

import json
import os
import shutil
import tempfile
import unittest

from strfind.config import DEFAULTS, Config
from pathlib import Path
from unittest import mock

from strfind import config as config_mod


class ConfigTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="strfind-cfg-")
        self.path = os.path.join(self.tmp, "sub", "config.json")

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def test_defaults_when_missing(self):
        cfg = Config(self.path).load()
        self.assertEqual(cfg.options["context_before"], 10)
        self.assertEqual(cfg.get("recent_dirs"), [])
        self.assertFalse(os.path.exists(self.path))

    def test_save_creates_parent_dir(self):
        cfg = Config(self.path).load()
        cfg.set("last_app", "Code")
        saved = cfg.save()
        self.assertTrue(os.path.isfile(saved))
        with open(saved, encoding="utf-8") as fh:
            self.assertEqual(json.loads(fh.read())["last_app"], "Code")

    def test_roundtrip(self):
        cfg = Config(self.path).load()
        cfg.add_recent("recent_dirs", r"D:\proj")
        cfg.add_recent("recent_queries", "TODO")
        cfg.update_options(case_sensitive=True, context_before=25, include="*.py")
        cfg.set_window(width=999, maximized=True)
        cfg.save()

        again = Config(self.path).load()
        self.assertEqual(again.get("recent_dirs"), [r"D:\proj"])
        self.assertEqual(again.options["context_before"], 25)
        self.assertTrue(again.options["case_sensitive"])
        self.assertEqual(again.options["include"], "*.py")
        self.assertEqual(again.window()["width"], 999)
        self.assertTrue(again.window()["maximized"])

    def test_recent_list_dedupes_and_limits(self):
        cfg = Config(self.path).load()
        for i in range(15):
            cfg.add_recent("recent_dirs", f"dir{i}", limit=10)
        self.assertEqual(len(cfg.get("recent_dirs")), 10)
        self.assertEqual(cfg.get("recent_dirs")[0], "dir14")
        cfg.add_recent("recent_dirs", "dir5")
        self.assertEqual(cfg.get("recent_dirs")[0], "dir5")
        self.assertEqual(cfg.get("recent_dirs").count("dir5"), 1)
        cfg.add_recent("recent_dirs", "   ")
        self.assertEqual(len(cfg.get("recent_dirs")), 10)

    def test_corrupt_json_backs_up_and_uses_defaults(self):
        os.makedirs(os.path.dirname(self.path), exist_ok=True)
        with open(self.path, "w", encoding="utf-8") as fh:
            fh.write("{ this is not json")
        cfg = Config(self.path).load()
        self.assertEqual(cfg.options["context_before"], 10)
        self.assertIsNotNone(cfg.load_error)
        self.assertIsNotNone(cfg.broken_backup)
        self.assertTrue(os.path.isfile(cfg.broken_backup))

    def test_non_dict_json_uses_defaults(self):
        os.makedirs(os.path.dirname(self.path), exist_ok=True)
        with open(self.path, "w", encoding="utf-8") as fh:
            json.dump([1, 2, 3], fh)
        cfg = Config(self.path).load()
        self.assertEqual(cfg.options["context_before"], 10)

    def test_unknown_keys_and_wrong_types_are_ignored(self):
        os.makedirs(os.path.dirname(self.path), exist_ok=True)
        with open(self.path, "w", encoding="utf-8") as fh:
            json.dump(
                {
                    "options": {"context_before": "not-a-number", "use_regex": True, "bogus": 1},
                    "recent_dirs": ["ok", 42],
                    "window": {"width": "wide"},
                    "unrelated": {"a": 1},
                },
                fh,
            )
        cfg = Config(self.path).load()
        self.assertEqual(cfg.options["context_before"], 10)
        self.assertTrue(cfg.options["use_regex"])
        self.assertNotIn("bogus", cfg.options)
        self.assertEqual(cfg.get("recent_dirs"), ["ok"])
        self.assertEqual(cfg.window()["width"], DEFAULTS["window"]["width"])

    def test_user_apps_add_find_remove(self):
        cfg = Config(self.path).load()
        self.assertTrue(cfg.add_user_app({"name": "我的编辑器", "path": r"C:\e\ed.exe"}))
        self.assertFalse(cfg.add_user_app({"name": "我的编辑器", "path": r"C:\e\ed.exe"}), "重复添加应被拒绝")
        self.assertTrue(cfg.add_user_app({"name": "另一个", "path": r"C:\f\f.exe"}))
        self.assertEqual(len(cfg.user_apps()), 2)
        self.assertTrue(cfg.remove_user_app("我的编辑器"))
        self.assertFalse(cfg.remove_user_app("不存在"))
        self.assertEqual(len(cfg.user_apps()), 1)
        cfg.save()
        self.assertEqual(Config(self.path).load().user_apps()[0]["name"], "另一个")

    def test_user_app_limit(self):
        cfg = Config(self.path).load()
        for i in range(25):
            cfg.add_user_app({"name": f"app{i}", "path": f"C:\\x\\app{i}.exe"}, limit=5)
        self.assertEqual(len(cfg.user_apps()), 5)

    def test_env_var_path_override(self):
        target = os.path.join(self.tmp, "env.json")
        old = os.environ.get("STRFIND_CONFIG")
        os.environ["STRFIND_CONFIG"] = target
        try:
            from strfind.config import config_path

            self.assertEqual(config_path(), __import__("pathlib").Path(target))
        finally:
            if old is None:
                del os.environ["STRFIND_CONFIG"]
            else:
                os.environ["STRFIND_CONFIG"] = old


class ConfigWriteFailureTest(unittest.TestCase):
    """写不进配置位置时**不能抛异常**（真实故障：PermissionError 冒到 Tk 回调里）。"""

    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="strfind-cfgfail-")
        # 用一个普通文件冒充目录：mkdir 它必然失败（NotADirectoryError 属于 OSError），
        # 比改权限更可移植，也不需要管理员权限。
        self.blocker = os.path.join(self.tmp, "blocker")
        with open(self.blocker, "w", encoding="utf-8") as fh:
            fh.write("我这里是文件，不是目录")
        self.blocked = os.path.join(self.blocker, "config.json")
        self.good = os.path.join(self.tmp, "fallback", "config.json")

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def candidates(self):
        return [Path(self.blocked), Path(self.good)]

    def test_explicit_unwritable_path_returns_none_and_records_error(self):
        cfg = Config(self.blocked).load()
        cfg.set("last_app", "Code")
        self.assertIsNone(cfg.save())
        self.assertIn("配置无法保存", cfg.save_error)
        self.assertIsNone(cfg.fallback_note)

    def test_default_location_falls_back_and_says_where(self):
        cfg = Config()
        cfg.path = Path(self.blocked)
        cfg.set("last_app", "记事本")
        with mock.patch.object(config_mod, "candidate_paths", return_value=self.candidates()):
            saved = cfg.save()
        self.assertEqual(saved, Path(self.good))
        self.assertIsNone(cfg.save_error)
        self.assertIn("备用位置", cfg.fallback_note)
        self.assertIn("记事本", Path(self.good).read_text(encoding="utf-8"))

    def test_fallback_file_is_read_back_on_next_launch(self):
        cfg = Config()
        cfg.path = Path(self.blocked)
        cfg.set("last_app", "记事本")
        with mock.patch.object(config_mod, "candidate_paths", return_value=self.candidates()):
            self.assertEqual(cfg.save(), Path(self.good))   # 先落到备用位置
            again = Config().load()                          # 下次启动要能读回来
        self.assertEqual(again.loaded_from, Path(self.good))
        self.assertEqual(again.get("last_app"), "记事本")

    def test_error_is_cleared_once_a_write_succeeds(self):
        cfg = Config(self.blocked)
        self.assertIsNone(cfg.save())
        self.assertIsNotNone(cfg.save_error)
        cfg.path = Path(self.tmp) / "ok" / "config.json"
        self.assertTrue(cfg.save())
        self.assertIsNone(cfg.save_error)

    def test_all_locations_blocked_fails_quietly(self):
        other = os.path.join(self.blocker, "second", "config.json")
        cfg = Config()
        cfg.path = Path(self.blocked)
        with mock.patch.object(config_mod, "candidate_paths",
                               return_value=[Path(self.blocked), Path(other)]):
            self.assertIsNone(cfg.save())
        self.assertIn("配置无法保存", cfg.save_error)


if __name__ == "__main__":
    unittest.main()

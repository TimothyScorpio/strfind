// sf_gui.h —— 主窗口（Win32 实现，对应 strfind/ui/main_window.py）。
#pragma once

#include <string>

namespace sf {

struct CliArgs;

// 启动 GUI。返回进程退出码：0 正常退出，3 表示无法创建窗口（提示改用 --cli）。
int runGui(const CliArgs& args);

// 供自检使用：无桌面环境下能不能建出主窗口
bool guiAvailable();

// 诊断/取证模式：真建窗口、真跑一次搜索、把窗口截成 PNG 后自己退出。
// 这样"界面能不能用"不需要外部自动化工具去启动 GUI 进程（那在无桌面的
// 受限会话里会因为句柄继承而挂住），产物就是一张图 + 一个退出码。
int runGuiSnapshot(const std::string& outPath, const CliArgs& args);

// 语言冒烟：建真窗口，用 WM_COMMAND 走一遍"帮助 > 语言"的 5 个菜单项，
// 校验窗口标题、菜单文字、单选勾选状态和写回配置。返回失败断言数。
int runLangSmoke(const CliArgs& args);

}  // namespace sf

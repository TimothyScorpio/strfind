// sf_opener.h —— Windows "打开方式"：应用发现 + 命令模板 + 启动。
// 对应 strfind/opener.py。
//
// 三种打开途径
//   1. 已知应用：KNOWN_APPS 内置常用编辑器/办公/浏览器，带"定位到行"的参数模板
//      （code -g "file:line" / notepad++ -n123 -a "file" / idea64 --line 123 "file"）。
//   2. 注册表 App Paths：枚举 HKLM/HKCU 的 …\CurrentVersion\App Paths，
//      把本机装过的程序列成"更多已注册应用"。
//   3. 系统"打开方式"对话框：rundll32.exe shell32.dll,OpenAs_RunDLL <file>，
//      以及 ShellExecuteW("open") 走默认程序。
//
// 所有对外函数都返回**命令列表**（纯函数、可单测），真正启动只发生在 launch* 里，
// 且始终使用参数列表 + CreateProcessW（无 shell），中文路径/空格/& 均安全。
#pragma once

#include <string>
#include <utility>
#include <vector>

#include "sf_json.h"

namespace sf {

// 一个可用来打开文件的应用。
// args / lineArgs 是参数模板，占位符：{file}（绝对路径）、{line}、{dir}。
// lineArgs 为空表示该应用不支持定位到行（回退 args）。
struct AppSpec {
    std::string name;
    std::string exe;                     // PATH/注册表里查的可执行文件名
    std::string path;                    // 绝对路径（自定义应用或已解析结果）
    std::string args = "\"{file}\"";     // 参数模板
    std::string lineArgs;                // 支持"定位到行"时的模板，空=不支持
    std::string group = "editor";        // editor | other | registered | user
    std::string note;

    bool supportsLine() const { return !lineArgs.empty(); }
};

struct LaunchResult {
    std::vector<std::string> command;
    std::string error;                   // 空 = ok
    bool fallback = false;

    bool ok() const { return error.empty(); }
};

// 内置常用应用；顺序即菜单顺序（24 项，与 Python KNOWN_APPS 逐字一致）
const std::vector<AppSpec>& knownApps();

// 构造完整命令行（含 exe）。line<=0 表示无行号。.cmd/.bat 自动用 cmd.exe /d /c 包装。
// exe 与 path 都为空 → 填 error 并返回空列表（Python 版在此抛 ValueError）。
std::vector<std::string> buildCommand(const AppSpec& spec, const std::string& file, long line,
                                      std::string& error);

// 系统"打开方式"对话框 / 资源管理器定位 / 终端，三条固定命令
std::vector<std::string> openAsCommand(const std::string& file);
std::vector<std::string> revealCommand(const std::string& file);
std::vector<std::string> terminalCommand(const std::string& dir);

// 枚举 App Paths 注册表项 → {exe 小写名, 绝对路径}（HKLM 先、HKCU 后，先到先得）
std::vector<std::pair<std::string, std::string>> registryAppPaths();

// 解析应用的绝对路径：显式 path → PATH → 注册表 App Paths → 常见安装目录；空串=没找到
std::string resolveAppPath(const AppSpec& spec);

// 本机**确实存在**的应用列表（菜单只列可点开的项）：known+user 逐个解析后按需追加注册表项
std::vector<AppSpec> detectApps(const std::vector<AppSpec>& userApps, bool withRegistry = true,
                                int registryLimit = 40);

// 用指定应用打开文件；失败时可回退到系统默认程序
LaunchResult launch(const AppSpec& spec, const std::string& file, long line,
                    bool fallbackDefault = true);
LaunchResult launchDefault(const std::string& file);
LaunchResult launchOpenAsDialog(const std::string& file);
LaunchResult launchReveal(const std::string& file);
LaunchResult launchTerminal(const std::string& dir);

// AppSpec <-> JSON 对象（7 个键，顺序 name,exe,path,args,line_args,group,note）
json::Ptr specToDict(const AppSpec& spec);
AppSpec specFromDict(const json::Ptr& data);

// 从路径/可执行文件名派生菜单里显示的应用名（去掉 .exe/.cmd/.bat 后缀），空→"自定义应用"
std::string baseAppName(const std::string& raw);

// 注册表 App Paths 项的键路径（导出仅供自测/调试）
const char* appPathsRegKey();
// App Paths 默认值清洗："C:\a\b.exe" "%1" %* → C:\a\b.exe（导出仅供自测）
std::string cleanExeValue(const std::string& value);

}  // namespace sf

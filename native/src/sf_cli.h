// sf_cli.h —— 命令行入口（对应 strfind/cli.py）。
//
// StrFind.exe --cli --root DIR --query STR [--regex --word --case --json ...]
// 输出格式（文本模式的分隔条、◆/▸ 符号、汇总行；JSON 的键名与结构）与 Python 版逐项对齐，
// 这样同一份样本目录可以让两个实现跑同一组参数做**逐字节差分**。
#pragma once

#include <string>
#include <vector>

#include "sf_engine.h"
#include "sf_models.h"

namespace sf {

struct CliArgs {
    bool cli = false;
    bool gui = false;
    std::string root;
    std::string query;
    bool caseSensitive = false;
    bool wholeWord = false;
    bool useRegex = false;
    std::string include;
    std::string exclude;
    std::vector<std::string> excludeDir;
    bool noRecursive = false;
    bool includeBinary = false;
    double maxMb = 10.0;
    int maxFiles = 0;
    std::string encoding;
    int workers = 0;
    int context = 10;
    int contextBefore = -1;
    int contextAfter = -1;
    bool json = false;
    bool showContext = false;
    int maxHits = 20;
    int top = 0;
    bool noIgnoreConfig = false;
    bool selfcheck = false;
    std::string selfcheckJson;
    std::string shot;  // --shot PATH：建窗、跑一次搜索、截图后退出（界面冒烟取证）
    int shotFile = -1;  // --shot-file N：截图前选中第 N 个文件（0 起）
    int shotHit = -1;   // --shot-hit N：截图前选中第 N 个匹配点（0 起）
    bool langSmoke = false;  // --lang-smoke：建窗后真的走菜单切换 5 种语言并校验
    bool help = false;
    bool version = false;
    // 解析失败时的提示（非空即需要打印后返回 2）
    std::string parseError;
    bool askedExit = false;  // --help / --version：打完就退出
    int exitCode = 0;
};

// 解析命令行（复刻 argparse 的选项与别名：--root/--dir、--query/--str、-C/--context …）
CliArgs parseArgs(int argc, const char* const* argv);
std::string helpText();
std::string versionText();

// 由选项参数构造 SearchOptions（含 --max-mb 夹到 >=0.001、context 夹到 >=0 等）
SearchOptions optionsFromArgs(const CliArgs& args);

// 跑一次无界面搜索，返回进程退出码
int runCli(const CliArgs& args);

// 把一次搜索结果渲染成 Python 版同结构的 JSON（--json 用）
std::string buildJsonPayload(const SearchOptions& opts, const SearchStats& stats,
                             const std::vector<FileHit>& hits, int maxHits, int top);

// 自检（在 sf_selfcheck.cpp 里实现：引擎 / 素材 / 界面三项）
int runSelfCheck(const CliArgs& args);

}  // namespace sf

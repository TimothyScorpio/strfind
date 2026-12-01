// main.cpp —— StrFind 原生可执行体入口。
//
// 链接成 /SUBSYSTEM:WINDOWS（双击不闪控制台），但保留 --cli 无界面模式：
// 被控制台启动时附着到父控制台，让文本/JSON 输出正常回到终端。
#include <windows.h>

#include <shellapi.h>  // CommandLineToArgvW

#include <cstdio>
#include <vector>

#include "sf_cli.h"
#include "sf_gui.h"
#include "sf_util.h"

namespace {

// GUI 子系统下从控制台启动时标准句柄可能是空的，附着父控制台并接管 CRT 流
void ensureConsoleForCli() {
    if (::GetFileType(::GetStdHandle(STD_OUTPUT_HANDLE)) != FILE_TYPE_UNKNOWN) return;
    if (::GetConsoleWindow() != nullptr) {
        // 有控制台但句柄没接上：重新指向 CONOUT$
        std::FILE* f = std::freopen("CONOUT$", "w", stdout);
        (void)f;
        f = std::freopen("CONOUT$", "w", stderr);
        (void)f;
        return;
    }
    if (::AttachConsole(ATTACH_PARENT_PROCESS)) {
        std::FILE* f = std::freopen("CONOUT$", "w", stdout);
        (void)f;
        f = std::freopen("CONOUT$", "w", stderr);
        (void)f;
    }
}

// 从 Unicode 命令行构造 UTF-8 argv。
// CRT 给的 argv 是 **ANSI（中文机器上是 GBK）**，直接当 UTF-8 用会把中文参数变成乱码，
// 所以这里绕过 CRT，自己解析 GetCommandLineW()。
std::vector<std::string> unicodeArgs() {
    std::vector<std::string> out;
    int n = 0;
    LPWSTR* raw = ::CommandLineToArgvW(::GetCommandLineW(), &n);
    if (!raw) return out;
    out.reserve(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) out.push_back(sf::utf16ToUtf8(raw[i]));
    ::LocalFree(raw);
    return out;
}

}  // namespace

int main(int /*argc*/, char** /*argv*/) {
    std::vector<std::string> rawArgs = unicodeArgs();
    std::vector<const char*> ptrs;
    ptrs.reserve(rawArgs.size());
    for (size_t i = 0; i < rawArgs.size(); ++i) ptrs.push_back(rawArgs[i].c_str());

    sf::CliArgs args = sf::parseArgs(static_cast<int>(ptrs.size()), ptrs.data());
    if (args.askedExit) return args.exitCode;
    if (!args.parseError.empty()) return 2;

    if (args.selfcheck || !args.selfcheckJson.empty()) return sf::runSelfCheck(args);
    if (args.langSmoke) return sf::runLangSmoke(args);
    if (!args.shot.empty()) return sf::runGuiSnapshot(args.shot, args);

    if (args.cli || !args.query.empty() || !args.root.empty()) {
        if (args.gui) return sf::runGui(args);
        if (args.query.empty() && args.root.empty()) {
            ensureConsoleForCli();
            std::fputs(sf::helpText().c_str(), stdout);
            std::fflush(stdout);
            return 2;
        }
        ensureConsoleForCli();
        return sf::runCli(args);
    }
    return sf::runGui(args);
}

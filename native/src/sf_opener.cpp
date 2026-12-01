// sf_opener.cpp —— 应用发现 + 命令模板 + 启动（sf_opener.h 的实现）。
//
// 三条铁律（都来自真实故障/测试）：
//   1. 模板里的引号只是给人看的：先把 {file}/{line}/{dir} 换成记号、切完词再回填，
//      含空格的中文路径才不会被拆成两个参数。
//   2. 启动走 shell 的激活路径（ShellExecuteExW），只有我们自己为 .cmd/.bat 包的那层
//      cmd.exe 才用 CreateProcessW——Win11 的记事本是打包应用，直接用 CreateProcessW
//      起它的 stub 会只起进程、不出窗口（连 cmd 里直呼 notepad.exe <文件> 也一样）。
//      ShellExecuteEx 和资源管理器/cmd 的 start 同一路径，能正确激活这类应用。
//   3. 任何一步失败都只记 error 字符串，不抛异常（异常会冒到界面回调里变成 traceback）。
#include "sf_opener.h"
#include "sf_i18n.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <utility>

#include "sf_util.h"

#include <shellapi.h>  // ShellExecuteW（必须在 windows.h 之后）
#include <shobjidl.h>  // IApplicationActivationManager：打包应用的正路激活

namespace sf {
namespace {

// 占位记号：0x01 'F' 0x01 / 0x01 'L' 0x01 / 0x01 'D' 0x01。
// 按字节构造而不用转义写法：一来源码要求不出现十六进制转义，二来 "转义F" 会被编译器当成
// 一个完整的十六进制转义（吃掉 F），字符根本不是预期的那个。
std::string mark(char which) {
    std::string s;
    s.push_back((char)1);
    s.push_back(which);
    s.push_back((char)1);
    return s;
}

const char* const kPlaceholders[3] = {"{file}", "{line}", "{dir}"};
const char kPlaceKeys[3] = {'F', 'L', 'D'};
const char* const kPlaceNames[3] = {"file", "line", "dir"};

AppSpec makeSpec(const std::string& name, const std::string& exe, const std::string& lineArgs,
                 const std::string& note, const std::string& group) {
    AppSpec s;
    s.name = name;
    s.exe = exe;
    s.lineArgs = lineArgs;
    s.note = note;
    s.group = group;
    return s;
}

}  // namespace

// --------------------------------------------------------------------------- 内置应用
// 顺序即菜单顺序，与 Python KNOWN_APPS 逐字一致（24 项）。
// 名字/备注保留中文原文（同时充当 i18n 表的键），菜单显示时才翻译——
// 这样切换语言不需要重建这份缓存，也不会有跨线程写静态数据的竞争。
const std::vector<AppSpec>& knownApps() {
    static const std::vector<AppSpec> apps = []() {
        std::vector<AppSpec> v;
        v.push_back(makeSpec("Visual Studio Code", "Code.exe", R"JOJO(-g "{file}:{line}")JOJO",
                             "code -g file:行", "editor"));
        v.push_back(makeSpec("VSCodium", "Codium.exe", R"JOJO(-g "{file}:{line}")JOJO", "", "editor"));
        v.push_back(makeSpec("Cursor", "Cursor.exe", R"JOJO(-g "{file}:{line}")JOJO", "", "editor"));
        v.push_back(
            makeSpec("Notepad++", "notepad++.exe", "-n{line} {file}", "-n 定位行", "editor"));
        v.push_back(makeSpec("Sublime Text", "subl.exe", "{file}:{line}", "", "editor"));
        v.push_back(makeSpec("gVim", "gvim.exe", "-c {line} {file}", "", "editor"));
        v.push_back(makeSpec("EmEditor", "emeditor.exe", "/l:{line} {file}", "", "editor"));
        v.push_back(makeSpec("Typora", "Typora.exe", "", "", "editor"));
        v.push_back(
            makeSpec("IntelliJ IDEA", "idea64.exe", "--line {line} {file}", "--line 定位行", "editor"));
        v.push_back(makeSpec("PyCharm", "pycharm64.exe", "--line {line} {file}", "", "editor"));
        v.push_back(makeSpec("WebStorm", "webstorm64.exe", "--line {line} {file}", "", "editor"));
        v.push_back(
            makeSpec("Visual Studio", "devenv.exe", "/File {file} /Line {line}", "", "editor"));
        v.push_back(makeSpec("记事本", "notepad.exe", "", "不支持定位行", "other"));
        v.push_back(makeSpec("写字板", "write.exe", "", "", "other"));
        v.push_back(makeSpec("Windows Terminal", "wt.exe", "", "", "other"));
        {
            AppSpec ps = makeSpec("PowerShell", "powershell.exe", "", "", "other");
            ps.args = R"JOJO(-NoExit -Command "Get-Content -LiteralPath '{file}'")JOJO";
            v.push_back(ps);
        }
        v.push_back(makeSpec("Google Chrome", "chrome.exe", "", "", "other"));
        v.push_back(makeSpec("Microsoft Edge", "msedge.exe", "", "", "other"));
        v.push_back(makeSpec("Firefox", "firefox.exe", "", "", "other"));
        v.push_back(makeSpec("Microsoft Word", "winword.exe", "", "", "other"));
        v.push_back(makeSpec("Microsoft Excel", "excel.exe", "", "", "other"));
        v.push_back(makeSpec("WPS Office", "wps.exe", "", "", "other"));
        v.push_back(makeSpec("Adobe Acrobat", "AcroRd32.exe", "", "", "other"));
        v.push_back(makeSpec("7-Zip 文件管理器", "7zFM.exe", "", "", "other"));
        return v;
    }();
    return apps;
}

// --------------------------------------------------------------------------- 注册表
const char* appPathsRegKey() { return "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths"; }

std::string cleanExeValue(const std::string& raw) {
    std::string value = trimAscii(raw);
    if (value.empty()) return "";
    if (value.front() == '"') {
        size_t end = value.find('"', 1);
        if (end != std::string::npos && end > 0) return trimAscii(value.substr(1, end - 1));
        // 只有一个引号：剥掉所有引号字符（Python 的 strip('"') 剥两端连续的引号）
        size_t a = 0, b = value.size();
        while (a < b && value[a] == '"') ++a;
        while (b > a && value[b - 1] == '"') --b;
        return value.substr(a, b - a);
    }
    // 未加引号时，参数一般以 %1 / %* 开头
    const char* markers[3] = {" %1", " %*", " /"};
    for (int i = 0; i < 3; ++i) {
        size_t idx = value.find(markers[i]);
        if (idx != std::string::npos && idx > 0) return trimAscii(value.substr(0, idx));
    }
    return value;
}

namespace {

void collectAppPathsView(HKEY hive, REGSAM view,
                         std::vector<std::pair<std::string, std::string>>& found,
                         std::set<std::string>& keys) {
    std::wstring wkey = utf8ToUtf16(appPathsRegKey());
    HKEY root = nullptr;
    if (::RegOpenKeyExW(hive, wkey.c_str(), 0, KEY_READ | view, &root) != ERROR_SUCCESS) return;
    DWORD index = 0;
    for (;;) {
        wchar_t nameBuf[512];
        DWORD cch = static_cast<DWORD>(sizeof(nameBuf) / sizeof(nameBuf[0]));
        LONG rc = ::RegEnumKeyExW(root, index, nameBuf, &cch, nullptr, nullptr, nullptr, nullptr);
        ++index;
        if (rc == ERROR_NO_MORE_ITEMS || rc == ERROR_MORE_DATA) {
            if (rc == ERROR_NO_MORE_ITEMS) break;
            continue;  // 名字过长：跳过这一项继续枚举
        }
        if (rc != ERROR_SUCCESS) break;
        std::string name = utf16ToUtf8(std::wstring(nameBuf, cch));

        HKEY sub = nullptr;
        if (::RegOpenKeyExW(root, utf8ToUtf16(name).c_str(), 0, KEY_READ, &sub) != ERROR_SUCCESS)
            continue;
        wchar_t valBuf[1024];
        DWORD cb = sizeof(valBuf);
        DWORD type = 0;
        LONG q = ::RegQueryValueExW(sub, L"", nullptr, &type, reinterpret_cast<LPBYTE>(valBuf), &cb);
        ::RegCloseKey(sub);
        if (q != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) continue;
        size_t chars = cb / sizeof(wchar_t);
        if (chars && valBuf[chars - 1] == 0) --chars;
        std::string exePath = cleanExeValue(utf16ToUtf8(std::wstring(valBuf, chars)));
        if (exePath.empty()) continue;
        std::string key = utf8Lower(path::basename(endsWithCI(name, ".exe") ? name : exePath));
        if (key.empty() || keys.count(key)) continue;  // 先到先得
        keys.insert(key);
        found.push_back(std::make_pair(key, exePath));
    }
    ::RegCloseKey(root);
}

// 进程内缓存：detectApps 会对每个内置应用调一次 resolveAppPath，别把注册表扫 24 遍
const std::map<std::string, std::string>& registryCache() {
    static const std::map<std::string, std::string> cache = [] {
        std::map<std::string, std::string> m;
        for (const auto& kv : registryAppPaths()) m[kv.first] = kv.second;
        return m;
    }();
    return cache;
}

// 复刻 shutil.which 的 Windows 语义：PATH 各段 + 当前目录，必要时补 PATHEXT 扩展名。
// 自己实现是为了不依赖 shell32 的 PathFindOnPath（其搜索顺序与 PATHEXT 细节不同）。
std::string whichOnPath(const std::string& exe) {
    if (exe.empty()) return "";
    std::string lower = utf8Lower(exe);
    if (lower.find('\\') != std::string::npos || lower.find('/') != std::string::npos ||
        lower.find(':') != std::string::npos) {
        if (!pathExists(exe)) return std::string();  // 带目录：按给定路径处理
        std::string abs = path::abspath(exe);
        return abs.empty() ? exe : abs;
    }
    std::vector<std::string> suffixes;
    suffixes.push_back("");
    if (path::extname(exe).empty()) {
        std::string pathext = path::getEnv("PATHEXT");
        if (pathext.empty()) pathext = ".COM;.EXE;.BAT;.CMD";
        size_t start = 0;
        for (;;) {
            size_t sep = pathext.find(';', start);
            std::string e = pathext.substr(start, sep == std::string::npos ? std::string::npos
                                                                           : sep - start);
            if (!e.empty()) suffixes.push_back(e);
            if (sep == std::string::npos) break;
            start = sep + 1;
        }
    }
    std::vector<std::string> dirs;
    dirs.push_back("");  // 当前目录（shutil.which 把 cwd 排在 PATH 之前）
    std::string pathVar = path::getEnv("PATH");
    size_t start = 0;
    for (;;) {
        size_t sep = pathVar.find(';', start);
        std::string d = pathVar.substr(start, sep == std::string::npos ? std::string::npos
                                                                        : sep - start);
        if (!d.empty()) dirs.push_back(d);
        if (sep == std::string::npos) break;
        start = sep + 1;
    }
    for (size_t i = 0; i < dirs.size(); ++i) {
        for (size_t j = 0; j < suffixes.size(); ++j) {
            std::string cand = path::join(dirs[i], exe + suffixes[j]);
            if (cand.empty()) continue;
            if (isRegularFile(cand)) {
                // 一律回填绝对路径：dirs[0] 是当前目录，join 出来是裸文件名，直接拿去
                // CreateProcessW 会随 cwd 变化（计划任务的 cwd 是 System32，曾因此把
                // "notepad.exe" 当成相对路径）。
                std::string abs = path::abspath(cand);
                return abs.empty() ? cand : abs;
            }
        }
    }
    return "";
}

std::vector<std::string> commonSearchDirs() {
    const char* envs[5] = {"ProgramFiles", "ProgramFiles(x86)", "ProgramW6432", "LOCALAPPDATA",
                           "ProgramData"};
    std::vector<std::string> out;
    for (int i = 0; i < 5; ++i) {
        std::string v = path::getEnv(envs[i]);
        if (!v.empty()) out.push_back(v);
    }
    std::string local = path::getEnv("LOCALAPPDATA");
    if (!local.empty()) out.push_back(path::join(local, "Programs"));
    std::vector<std::string> kept;
    for (size_t i = 0; i < out.size(); ++i)
        if (isDirectory(out[i])) kept.push_back(out[i]);
    return kept;
}

// 展开 base\*\exe 一层通配（glob.iglob 等价）：中间那层必须是目录
std::string globOneLevel(const std::string& base, const std::string& exe) {
    std::wstring pattern = utf8ToUtf16(path::join(base, "*"));
    WIN32_FIND_DATAW fd{};
    HANDLE h = ::FindFirstFileW(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return "";
    std::string hit;
    do {
        std::wstring name = fd.cFileName;
        if (name == L"." || name == L"..") continue;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) continue;
        std::string cand = path::join(path::join(base, utf16ToUtf8(name)), exe);
        if (pathExists(cand)) {
            hit = cand;
            break;
        }
    } while (::FindNextFileW(h, &fd));
    ::FindClose(h);
    return hit;
}

}  // namespace

std::vector<std::pair<std::string, std::string>> registryAppPaths() {
    std::vector<std::pair<std::string, std::string>> found;
    std::set<std::string> keys;
    const REGSAM views[2] = {KEY_WOW64_64KEY, KEY_WOW64_32KEY};
    HKEY hives[2] = {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER};
    // HKLM 先、HKCU 后；每个 hive 再试 64/32 两个视图，任何打开失败静默跳过
    for (int h = 0; h < 2; ++h)
        for (int v = 0; v < 2; ++v) collectAppPathsView(hives[h], views[v], found, keys);
    return found;
}

std::string resolveAppPath(const AppSpec& spec) {
    if (!spec.path.empty() && pathExists(spec.path)) return spec.path;
    if (spec.exe.empty()) return "";
    std::string hit = whichOnPath(spec.exe);
    if (!hit.empty() && pathExists(hit)) return hit;
    {
        const std::map<std::string, std::string>& reg = registryCache();
        std::map<std::string, std::string>::const_iterator it = reg.find(utf8Lower(spec.exe));
        if (it != reg.end() && !it->second.empty() && pathExists(it->second)) return it->second;
    }
    const std::vector<std::string> bases = commonSearchDirs();
    for (size_t i = 0; i < bases.size(); ++i) {
        const std::string& base = bases[i];
        const std::string cands[4] = {path::join(base, spec.exe),
                                      path::join(path::join(base, spec.name), spec.exe),
                                      path::join(path::join(base, "Microsoft"),
                                                 path::join("Office", spec.exe)),
                                      path::join(path::join(base, "Microsoft Office"),
                                                 path::join("root", path::join("Office16",
                                                                               spec.exe)))};
        for (int c = 0; c < 4; ++c)
            if (pathExists(cands[c])) return cands[c];
        std::string g = globOneLevel(base, spec.exe);
        if (!g.empty() && pathExists(g)) return g;
    }
    return "";
}

std::vector<AppSpec> detectApps(const std::vector<AppSpec>& userApps, bool withRegistry,
                                int registryLimit) {
    std::vector<AppSpec> out;
    std::set<std::string> seen;  // (name.lower(), path.lower()) 拼成的去重键
    std::vector<AppSpec> all = knownApps();
    all.insert(all.end(), userApps.begin(), userApps.end());
    for (size_t i = 0; i < all.size(); ++i) {
        std::string p = resolveAppPath(all[i]);
        if (p.empty()) continue;  // 本机没装的不上菜单
        std::string key = utf8Lower(all[i].name) + "\n" + utf8Lower(p);
        if (!seen.insert(key).second) continue;
        AppSpec filled = all[i];
        filled.path = p;  // 解析到的绝对路径回填
        out.push_back(filled);
    }
    if (!withRegistry) return out;

    std::vector<std::pair<std::string, std::string>> reg = registryAppPaths();
    std::sort(reg.begin(), reg.end(),
              [](const std::pair<std::string, std::string>& a,
                 const std::pair<std::string, std::string>& b) { return a.first < b.first; });
    std::set<std::string> knownExes;
    for (size_t i = 0; i < out.size(); ++i)
        if (!out[i].exe.empty()) knownExes.insert(utf8Lower(out[i].exe));
    std::vector<AppSpec> extras;
    for (size_t i = 0; i < reg.size(); ++i) {
        const std::string& exeKey = reg[i].first;
        const std::string& p = reg[i].second;
        if (knownExes.count(exeKey) || !endsWithCI(exeKey, ".exe")) continue;
        if (!pathExists(p)) continue;
        std::string base = path::basename(p);
        std::string name = endsWithCI(base, ".exe") ? base.substr(0, base.size() - 4) : base;
        bool dup = false;
        for (size_t k = 0; k < out.size(); ++k) {
            if (utf8Lower(out[k].name) == utf8Lower(name)) {
                dup = true;
                break;
            }
        }
        if (dup) continue;
        AppSpec a;
        a.name = name;
        a.exe = base;
        a.path = p;
        a.group = "registered";
        extras.push_back(a);
        if (static_cast<int>(extras.size()) >= registryLimit) break;
    }
    out.insert(out.end(), extras.begin(), extras.end());
    return out;
}

// --------------------------------------------------------------------------- 命令构造
namespace {

// 按模板切词，但**路径、行号等实际值不参与切词**：先换成记号，切完词再回填。
// 反过来先填路径再切词，"项目 名.py" 就会被拆成两个参数，目标应用拿到错误的路径。
std::vector<std::string> splitTemplate(const std::string& tmpl,
                                       const std::map<std::string, std::string>& mapping) {
    std::string guarded = tmpl;
    for (int i = 0; i < 3; ++i) replaceAll(guarded, kPlaceholders[i], mark(kPlaceKeys[i]));
    // shlexSplitWindows 对不配对的引号不报错（非 POSIX 模式原样保留引号），所以绝不抛异常
    std::vector<std::string> tokens = shlexSplitWindows(guarded);
    std::vector<std::string> out;
    for (size_t t = 0; t < tokens.size(); ++t) {
        std::string tok = trimAscii(tokens[t]);
        if (tok.empty()) continue;
        if (tok.size() >= 2 && tok.front() == tok.back() &&
            (tok.front() == '"' || tok.front() == '\''))
            tok = tok.substr(1, tok.size() - 2);
        for (int i = 0; i < 3; ++i) {
            std::string m = mark(kPlaceKeys[i]);
            if (tok.find(m) == std::string::npos) continue;
            std::map<std::string, std::string>::const_iterator it = mapping.find(kPlaceNames[i]);
            replaceAll(tok, m, it == mapping.end() ? std::string() : it->second);
        }
        if (!tok.empty()) out.push_back(tok);
    }
    return out;
}

// buildCommand 为 .cmd/.bat 加的外壳：cmd.exe /d /c ...。只有这种内部包装才隐藏黑框，
// 其余（记事本、编辑器、PowerShell、终端）一律不加 CREATE_NO_WINDOW：Win11 上那个标志
// 会让记事本之类启动器只起进程、不出窗口。
bool isCmdWrapper(const std::vector<std::string>& cmd) {
    return cmd.size() >= 3 && endsWithCI(cmd[0], "cmd.exe") && cmd[1] == "/d" && cmd[2] == "/c";
}

// Win11 的记事本是打包应用，System32\notepad.exe 只是把它带起来的 launcher。在部分机器上，
// 用 CreateProcessW / ShellExecute 起这个 launcher 只会留下后台进程、不出窗口。文档化的
// 正路是 IApplicationActivationManager::ActivateApplication（AUMID 固定，publisher hash
// 全平台一致）。失败时调用方会照常回退到 shell 激活，因此这里吞掉所有错误。
bool activatePackagedApp(const wchar_t* aumid, const std::wstring& args, DWORD& pidOut) {
    pidOut = 0;
    // UI 线程本来就在 STA；重复初始化是幂等的，返回 RPC_E_CHANGED_MODE 也不影响后面。
    ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IApplicationActivationManager* mgr = nullptr;
    HRESULT hr = ::CoCreateInstance(CLSID_ApplicationActivationManager, nullptr,
                                    CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&mgr));
    if (FAILED(hr) || !mgr) return false;
    hr = mgr->ActivateApplication(aumid, args.c_str(), AO_NONE, &pidOut);
    mgr->Release();
    return SUCCEEDED(hr) && pidOut != 0;
}

}  // namespace

std::vector<std::string> buildCommand(const AppSpec& spec, const std::string& file, long line,
                                      std::string& error) {
    error.clear();
    const std::string exe = !spec.path.empty() ? spec.path : spec.exe;
    if (exe.empty()) {
        error = i18n::trf("应用 '{0}' 既没有 path 也没有 exe", {spec.name});
        return std::vector<std::string>();
    }
    const std::string abspath = path::abspath(file);
    std::map<std::string, std::string> mapping;
    mapping["file"] = abspath;
    mapping["line"] = line > 0 ? std::to_string(line) : std::string();
    mapping["dir"] = path::dirname(abspath);
    const std::string& tmpl = (line > 0 && !spec.lineArgs.empty()) ? spec.lineArgs : spec.args;
    std::vector<std::string> args = splitTemplate(tmpl, mapping);

    std::vector<std::string> cmd;
    cmd.push_back(exe);
    cmd.insert(cmd.end(), args.begin(), args.end());
    if (endsWithCI(exe, ".cmd") || endsWithCI(exe, ".bat")) {
        std::vector<std::string> wrapped;
        wrapped.push_back("cmd.exe");
        wrapped.push_back("/d");
        wrapped.push_back("/c");
        wrapped.insert(wrapped.end(), cmd.begin(), cmd.end());
        cmd.swap(wrapped);
    }
    return cmd;
}

std::vector<std::string> openAsCommand(const std::string& file) {
    return {"rundll32.exe", "shell32.dll,OpenAs_RunDLL", path::abspath(file)};
}

std::vector<std::string> revealCommand(const std::string& file) {
    return {"explorer.exe", "/select," + path::abspath(file)};
}

std::vector<std::string> terminalCommand(const std::string& dir) {
    return {"cmd.exe", "/K", "cd /D", path::abspath(dir)};
}

// --------------------------------------------------------------------------- 启动
LaunchResult launchDefault(const std::string& file) {
    LaunchResult res;
    const std::string abs = path::abspath(file);
    // ShellExecuteW("open") 等价 os.startfile：走系统关联的默认程序
    HINSTANCE h = ::ShellExecuteW(nullptr, L"open", utf8ToUtf16(abs).c_str(), nullptr, nullptr,
                                  SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(h) <= 32) {
        res.error = i18n::trf("默认程序打开失败：{0}",
                              {osErrorMessage(static_cast<DWORD>(reinterpret_cast<INT_PTR>(h)))});
        return res;
    }
    res.command.push_back("os.startfile " + abs);
    return res;
}

LaunchResult launch(const AppSpec& spec, const std::string& file, long line, bool fallbackDefault) {
    LaunchResult res;
    std::string err;
    std::vector<std::string> cmd = buildCommand(spec, file, line, err);
    if (!err.empty()) {
        res.error = i18n::trf("无法构造命令：{0}", {err});  // 构造失败绝不启动进程
        return res;
    }
    res.command = cmd;
    if (isCmdWrapper(cmd)) {
        // 内部自己包的 cmd.exe /d /c 外壳：仍用 CreateProcessW 并隐藏黑框。
        LaunchOutcome lo = launchProcess(cmd, "", true);
        if (lo.ok) return res;
        res.error = i18n::trf("{0} 启动失败：{1}", {spec.name, lo.error});
    } else {
        // 走 shell 激活路径（等价于 cmd 的 start / 资源管理器双击）：Win11 的记事本等
        // 打包应用只有这样才能把窗口带出来；直接 CreateProcessW 起它的 stub 会静默退出。
        std::string params;
        for (size_t i = 1; i < cmd.size(); ++i) {
            if (i > 1) params.push_back(' ');
            params += quoteArgForCmdline(cmd[i]);
        }
        std::wstring wfile = utf8ToUtf16(cmd[0]);
        std::wstring wparams = utf8ToUtf16(params);
        // 打包版记事本：先走 AUMID 激活，成功就不再用它的 System32 launcher
        // （launcher 在部分机器上只起后台进程、不出窗口）。
        DWORD appxPid = 0;
        if (spec.exe == "notepad.exe" &&
            activatePackagedApp(L"Microsoft.WindowsNotepad_8wekyb3d8bbwe!App", wparams,
                                appxPid)) {
            ::AllowSetForegroundWindow(appxPid);
            debugLog("launch appx notepad pid=" + std::to_string(appxPid) + " params=" + params);
            return res;
        }
        SHELLEXECUTEINFOW sei;
        std::memset(&sei, 0, sizeof(sei));
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOCLOSEPROCESS;
        sei.lpFile = wfile.c_str();
        sei.lpParameters = wparams.empty() ? nullptr : wparams.c_str();
        sei.nShow = SW_SHOWNORMAL;
        if (::ShellExecuteExW(&sei)) {
            // 让新窗口能抢到前台（否则会开在 StrFind 后面，看起来像"没反应"）。
            if (sei.hProcess) {
                ::AllowSetForegroundWindow(::GetProcessId(sei.hProcess));
                ::CloseHandle(sei.hProcess);
            }
            debugLog("launch shell: file=" + cmd[0] + " params=" + params);
        } else {
            res.error = i18n::trf("{0} 启动失败：{1}",
                                  {spec.name, osErrorMessage(::GetLastError())});
        }
    }
    if (res.ok()) return res;
    if (fallbackDefault) {
        LaunchResult dflt = launchDefault(file);
        if (dflt.ok()) res.fallback = true;  // ok() 仍是 false：用户看到的是"回退着打开了"
    }
    return res;
}

LaunchResult launchOpenAsDialog(const std::string& file) {
    LaunchResult res;
    res.command = openAsCommand(file);
    LaunchOutcome lo = launchProcess(res.command, "", false);  // rundll32 是 GUI，不要隐藏
    if (!lo.ok) res.error = i18n::trf("打开系统对话框失败：{0}", {lo.error});
    return res;
}

LaunchResult launchReveal(const std::string& file) {
    LaunchResult res;
    res.command = revealCommand(file);
    LaunchOutcome lo = launchProcess(res.command, "", false);  // explorer 是 GUI，不要隐藏
    if (!lo.ok) res.error = lo.error;
    return res;
}

LaunchResult launchTerminal(const std::string& dir) {
    LaunchResult res;
    res.command = terminalCommand(dir);
    // 终端必须**可见**：CREATE_NO_WINDOW 会造一个没有窗口的控制台。
    LaunchOutcome lo = launchProcess(res.command, "", false);
    if (!lo.ok) res.error = lo.error;
    return res;
}

// --------------------------------------------------------------------------- 序列化
json::Ptr specToDict(const AppSpec& spec) {
    json::Ptr o = json::Value::makeObject();
    o->set("name", json::Value::makeString(spec.name));
    o->set("exe", json::Value::makeString(spec.exe));
    o->set("path", json::Value::makeString(spec.path));
    o->set("args", json::Value::makeString(spec.args));
    o->set("line_args", json::Value::makeString(spec.lineArgs));
    o->set("group", json::Value::makeString(spec.group));
    o->set("note", json::Value::makeString(spec.note));
    return o;
}

std::string baseAppName(const std::string& raw) {
    std::string base = path::basename(trimAscii(raw));
    if (base.empty()) base = "自定义应用";
    if (!path::extname(base).empty())
        base = base.size() >= 4 ? base.substr(0, base.size() - 4) : std::string();
    return base;
}

AppSpec specFromDict(const json::Ptr& data) {
    AppSpec spec;  // args/group 保持 dataclass 默认值
    static const char* kKeys[7] = {"name", "exe", "path", "args", "line_args", "group", "note"};
    std::map<std::string, std::string> clean;
    if (data && data->isObject()) {
        for (size_t i = 0; i < data->members.size(); ++i) {
            const std::string& k = data->members[i].first;
            const json::Ptr& v = data->members[i].second;
            bool allowed = false;
            for (int j = 0; j < 7; ++j)
                if (k == kKeys[j]) allowed = true;
            if (!allowed || !v || !v->isString()) continue;  // 未知键/非字符串一律丢弃
            clean[k] = v->s;
        }
    }
    spec.name = clean.count("name") ? clean["name"] : std::string();
    if (spec.name.empty()) {
        // 对齐 Python：_base_app_name(clean.get("path") or clean.get("exe"))
        std::string src;
        if (clean.count("path")) src = clean["path"];
        if (src.empty() && clean.count("exe")) src = clean["exe"];
        spec.name = baseAppName(src);
    }
    if (clean.count("exe")) spec.exe = clean["exe"];
    if (clean.count("path")) spec.path = clean["path"];
    if (clean.count("args")) spec.args = clean["args"];
    if (clean.count("line_args")) spec.lineArgs = clean["line_args"];
    spec.group = clean.count("group") ? clean["group"] : "user";
    if (clean.count("note")) spec.note = clean["note"];
    return spec;
}

}  // namespace sf


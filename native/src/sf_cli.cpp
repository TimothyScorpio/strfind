// sf_cli.cpp —— 命令行模式（sf_cli.h 的实现之一）：参数解析 + 文本/JSON 输出。
#include "sf_cli.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "sf_json.h"
#include "sf_text.h"
#include "sf_util.h"
#include "sf_version.h"

namespace sf {

namespace {

// 控制台输出：直接写 UTF-8 字节，避免 Windows 默认 GBK 代码页把中文/箭头写坏。
// Python 侧是 stream.reconfigure(encoding="utf-8")，等价。
void writeStream(HANDLE h, const std::string& data) {
    if (data.empty()) return;
    static bool configured = false;
    if (!configured) {
        configured = true;
        if (::GetFileType(h) == FILE_TYPE_CHAR) ::SetConsoleOutputCP(65001);
    }
    DWORD off = 0;
    while (off < data.size()) {
        DWORD written = 0;
        if (!::WriteFile(h, data.data() + off, static_cast<DWORD>(data.size() - off), &written,
                         nullptr) || written == 0)
            break;
        off += written;
    }
}

void out(const std::string& s) { writeStream(::GetStdHandle(STD_OUTPUT_HANDLE), s); }
void err(const std::string& s) { writeStream(::GetStdHandle(STD_ERROR_HANDLE), s); }

bool looksLikeOption(const char* a) {
    return a && a[0] == '-' && a[1] != 0 && !(a[1] >= '0' && a[1] <= '9');
}

struct Parser {
    CliArgs a;
    size_t i = 1;
    int argc = 0;
    const char* const* argv = nullptr;

    bool value(const char* name, std::string& out) {
        if (i + 1 >= static_cast<size_t>(argc)) {
            a.parseError = std::string("选项 --") .append(name) + " 需要一个参数";
            return false;
        }
        out = argv[++i];
        return true;
    }
    bool intValue(const char* name, long long& out) {
        std::string v;
        if (!value(name, v)) return false;
        int64_t n = 0;
        if (!parseInt(v, n)) {
            a.parseError = std::string("选项 --") .append(name) + " 需要整数，收到 " + v;
            return false;
        }
        out = static_cast<long long>(n);
        return true;
    }
    bool doubleValue(const char* name, double& out) {
        std::string v;
        if (!value(name, v)) return false;
        if (!parseDouble(v, out)) {
            a.parseError = std::string("选项 --") .append(name) + " 需要数字，收到 " + v;
            return false;
        }
        return true;
    }
    void unknown(const std::string& what) {
        if (a.parseError.empty()) a.parseError = "unrecognized arguments: " + what;
    }
};

}  // namespace

std::string versionText() { return std::string(SF_PRODUCT_NAME " ") + SF_VERSION_STRING + "\n"; }

std::string helpText() {
    std::string h;
    h += "usage: strfind [--cli | --gui] [--root DIR] [--query STR] [--case] [--word]\n";
    h += "               [--regex] [--include PATS] [--exclude PATS]\n";
    h += "               [--exclude-dir DIR] [--no-recursive] [--include-binary]\n";
    h += "               [--max-mb MB] [--max-files N] [--encoding ENC] [--workers N]\n";
    h += "               [-C N] [--context-before N] [--context-after N] [--json]\n";
    h += "               [--show-context] [--max-hits N] [--top N] [--no-ignore-config]\n";
    h += "               [--selfcheck] [--selfcheck-json PATH] [--version] [-h]\n\n";
    h += "StrFind 字符串查找工具：指定目录搜索字符串，显示匹配数量与上下 N 行预览。\n\n";
    h += "options:\n";
    h += "  --cli, --gui          无界面模式 / 显式打开 GUI（默认打开 GUI）\n";
    h += "  --root, --dir DIR     搜索目录 (R1)\n";
    h += "  --query, --str STR    要搜索的字符串/正则 (R2)\n";
    h += "  --case                区分大小写\n";
    h += "  --word                全词匹配\n";
    h += "  --regex               把关键字当作正则表达式\n";
    h += "  --include PATS        仅这些文件，如 \"*.py,*.md\"\n";
    h += "  --exclude PATS        排除这些文件，如 \"*.min.js\"\n";
    h += "  --exclude-dir DIR     追加要跳过的目录名，可多次\n";
    h += "  --no-recursive        不递归子目录\n";
    h += "  --include-binary      不跳过二进制文件\n";
    h += "  --max-mb MB           单文件体积上限 MB（默认 10）\n";
    h += "  --max-files N         最多返回多少个匹配文件，0=不限\n";
    h += "  --encoding ENC        强制编码，如 gbk / utf-8（默认自动）\n";
    h += "  --workers N           并行线程数，0=自动\n";
    h += "  -C, --context N       上下各显示 N 行（默认 10, R3）\n";
    h += "  --context-before N    只覆盖上方行数\n";
    h += "  --context-after N     只覆盖下方行数\n";
    h += "  --json                输出 JSON（含上下文字符串，便于程序断言）\n";
    h += "  --show-context        文本模式下打印上下文行\n";
    h += "  --max-hits N          每个文件最多展开多少个匹配点（默认 20）\n";
    h += "  --top N               文本模式最多显示多少个文件，0=全部\n";
    h += "  --no-ignore-config    不使用默认排除目录（含 .git/node_modules 等）\n";
    h += "  --selfcheck           自检：引擎搜索、素材、界面能否正常\n";
    h += "  --selfcheck-json PATH 把自检结果写入这个 JSON 文件\n";
    h += "  --shot PATH           界面冒烟：建窗、搜索、截图后退出（QA 用）\n";
    h += "  --shot-file N         配合 --shot 选中第 N 个文件（0 起）\n";
    h += "  --shot-hit N          配合 --shot 选中第 N 个匹配点（0 起）\n";
    h += "  --lang-smoke          界面冒烟：建窗后走菜单切换 5 种语言并校验（QA 用）\n";
    h += "  --version             显示版本\n";
    h += "  -h, --help            显示本帮助\n";
    return h;
}

CliArgs parseArgs(int argc, const char* const* argv) {
    Parser p;
    p.argc = argc;
    p.argv = argv;
    for (p.i = 1; p.i < static_cast<size_t>(argc); ++p.i) {
        std::string arg = argv[p.i];
        std::string inlineValue;
        bool hasInline = false;
        std::string name = arg;
        size_t eq = arg.find('=');
        if (eq != std::string::npos && arg.compare(0, 2, "--") == 0) {
            name = arg.substr(0, eq);
            inlineValue = arg.substr(eq + 1);
            hasInline = true;
        }
        // 带参数的选项统一处理：先尝试内联值，否则吃掉下一个 argv
        auto takeValue = [&](const char* optName, std::string& dst) -> bool {
            if (hasInline) {
                dst = inlineValue;
                return true;
            }
            return p.value(optName, dst);
        };
        long long n = 0;
        double d = 0.0;
        if (name == "--cli") {
            p.a.cli = true;
        } else if (name == "--gui") {
            p.a.gui = true;
        } else if (name == "--root" || name == "--dir") {
            if (!takeValue("root", p.a.root)) break;
        } else if (name == "--query" || name == "--str") {
            if (!takeValue("query", p.a.query)) break;
        } else if (name == "--case") {
            p.a.caseSensitive = true;
        } else if (name == "--word") {
            p.a.wholeWord = true;
        } else if (name == "--regex") {
            p.a.useRegex = true;
        } else if (name == "--include") {
            if (!takeValue("include", p.a.include)) break;
        } else if (name == "--exclude") {
            if (!takeValue("exclude", p.a.exclude)) break;
        } else if (name == "--exclude-dir") {
            std::string v;
            if (!takeValue("exclude-dir", v)) break;
            p.a.excludeDir.push_back(v);
        } else if (name == "--no-recursive") {
            p.a.noRecursive = true;
        } else if (name == "--include-binary") {
            p.a.includeBinary = true;
        } else if (name == "--max-mb") {
            if (hasInline) {
                if (!parseDouble(inlineValue, p.a.maxMb)) {
                    p.unknown(arg);
                    break;
                }
            } else if (!p.doubleValue("max-mb", p.a.maxMb))
                break;
        } else if (name == "--max-files") {
            if (!p.intValue("max-files", n)) break;
            p.a.maxFiles = static_cast<int>(n);
        } else if (name == "--encoding") {
            if (!takeValue("encoding", p.a.encoding)) break;
        } else if (name == "--workers") {
            if (!p.intValue("workers", n)) break;
            p.a.workers = static_cast<int>(n);
        } else if (name == "-C" || name == "--context") {
            if (!p.intValue("context", n)) break;
            p.a.context = static_cast<int>(n);
        } else if (name == "--context-before") {
            if (!p.intValue("context-before", n)) break;
            p.a.contextBefore = static_cast<int>(n);
        } else if (name == "--context-after") {
            if (!p.intValue("context-after", n)) break;
            p.a.contextAfter = static_cast<int>(n);
        } else if (name == "--json") {
            p.a.json = true;
        } else if (name == "--show-context") {
            p.a.showContext = true;
        } else if (name == "--max-hits") {
            if (!p.intValue("max-hits", n)) break;
            p.a.maxHits = static_cast<int>(n);
        } else if (name == "--top") {
            if (!p.intValue("top", n)) break;
            p.a.top = static_cast<int>(n);
        } else if (name == "--no-ignore-config") {
            p.a.noIgnoreConfig = true;
        } else if (name == "--selfcheck") {
            p.a.selfcheck = true;
        } else if (name == "--selfcheck-json") {
            if (!takeValue("selfcheck-json", p.a.selfcheckJson)) break;
        } else if (name == "--shot") {
            if (!takeValue("shot", p.a.shot)) break;
        } else if (name == "--shot-file") {
            if (!p.intValue("shot-file", n)) break;
            p.a.shotFile = static_cast<int>(n);
        } else if (name == "--shot-hit") {
            if (!p.intValue("shot-hit", n)) break;
            p.a.shotHit = static_cast<int>(n);
        } else if (name == "--lang-smoke") {
            p.a.langSmoke = true;
        } else if (name == "--version") {
            out(versionText());
            p.a.askedExit = true;
            p.a.exitCode = 0;
            break;
        } else if (name == "-h" || name == "--help") {
            out(helpText());
            p.a.askedExit = true;
            p.a.exitCode = 0;
            break;
        } else {
            p.unknown(arg);
            break;
        }
    }
    if (!p.a.askedExit && p.a.parseError.empty() && p.i < static_cast<size_t>(argc))
        p.unknown(argv[p.i]);
    if (!p.a.parseError.empty()) {
        err("strfind: error: " + p.a.parseError + "\n");
        p.a.exitCode = 2;
    }
    return p.a;
}

SearchOptions optionsFromArgs(const CliArgs& args) {
    SearchOptions o;
    o.root = path::abspath(args.root);
    o.query = args.query;
    o.caseSensitive = args.caseSensitive;
    o.wholeWord = args.wholeWord;
    o.useRegex = args.useRegex;
    int before = args.contextBefore >= 0 ? args.contextBefore : args.context;
    int after = args.contextAfter >= 0 ? args.contextAfter : args.context;
    o.contextBefore = before > 0 ? before : 0;
    o.contextAfter = after > 0 ? after : 0;
    o.includeGlobs = parseGlobList(args.include);
    o.excludeGlobs = parseGlobList(args.exclude);
    if (args.noIgnoreConfig) {
        o.excludeDirs.push_back("$recycle.bin");
        o.excludeDirs.push_back("system volume information");
    } else {
        o.excludeDirs = defaultExcludeDirs();  // --exclude-dir 是**追加**，不是替换默认值
    }
    for (size_t i = 0; i < args.excludeDir.size(); ++i)
        if (!args.excludeDir[i].empty()) o.excludeDirs.push_back(args.excludeDir[i]);
    o.recursive = !args.noRecursive;
    o.skipBinary = !args.includeBinary;
    o.maxFileMb = args.maxMb < 0.001 ? 0.001 : args.maxMb;
    o.encoding = args.encoding;
    o.maxFiles = args.maxFiles > 0 ? args.maxFiles : 0;
    o.workers = args.workers > 0 ? args.workers : 0;
    return o;
}

// ---------------------------------------------------------------- JSON 输出

namespace {

json::Ptr windowToJson(const text::Window& w) {
    json::Ptr o = json::Value::makeObject();
    o->set("path", json::Value::makeString(w.path));
    o->set("encoding", json::Value::makeString(w.encoding));
    o->set("total_lines", json::Value::makeInt(w.totalLines));
    o->set("first_line", json::Value::makeInt(w.firstLine));
    o->set("last_line", json::Value::makeInt(w.lastLine));
    o->set("center_line", json::Value::makeInt(w.centerLine));
    o->set("truncated", json::Value::makeBool(w.truncated));
    o->set("error", w.error.empty() ? json::Value::makeNull() : json::Value::makeString(w.error));
    json::Ptr arr = json::Value::makeArray();
    for (size_t i = 0; i < w.lines.size(); ++i) {
        json::Ptr one = json::Value::makeObject();
        one->set("line", json::Value::makeInt(w.lines[i].first));
        one->set("text", json::Value::makeString(w.lines[i].second));
        arr->pushBack(one);
    }
    o->set("lines", arr);
    return o;
}

json::Ptr fileToJson(const FileHit& hit, const SearchOptions& opts, int maxHits) {
    json::Ptr o = json::Value::makeObject();
    o->set("path", json::Value::makeString(hit.path));
    o->set("encoding", json::Value::makeString(hit.encoding));
    o->set("occurrences", json::Value::makeInt(hit.occurrences));
    o->set("hit_lines", json::Value::makeInt(hit.hitLines()));
    o->set("truncated_hits", json::Value::makeBool(hit.truncatedHits));
    json::Ptr hits = json::Value::makeArray();
    for (size_t i = 0; i < hit.hits.size(); ++i) {
        const LineHit& lh = hit.hits[i];
        json::Ptr one = json::Value::makeObject();
        one->set("line", json::Value::makeInt(lh.lineNo));
        one->set("count", json::Value::makeInt(lh.count));
        json::Ptr spans = json::Value::makeArray();
        for (size_t k = 0; k < lh.spans.size(); ++k) {
            json::Ptr pair = json::Value::makeArray();
            pair->pushBack(json::Value::makeInt(lh.spans[k].first));
            pair->pushBack(json::Value::makeInt(lh.spans[k].second));
            spans->pushBack(pair);
        }
        one->set("spans", spans);
        one->set("text", json::Value::makeString(lh.excerpt));
        hits->pushBack(one);
    }
    o->set("hits", hits);
    o->set("relpath", json::Value::makeString(path::relpath(hit.path, opts.root)));

    int shown = maxHits < 1 ? 1 : maxHits;
    if (shown > static_cast<int>(hit.hits.size())) shown = static_cast<int>(hit.hits.size());
    json::Ptr expanded = json::Value::makeArray();
    json::Ptr windows = json::Value::makeObject();
    text::TextCache cache(1);
    const std::string* forced = opts.encoding.empty() ? nullptr : &opts.encoding;
    for (int i = 0; i < shown; ++i) {
        const LineHit& lh = hit.hits[i];
        expanded->pushBack(json::Value::makeInt(lh.lineNo));
        text::Window w = text::readWindow(hit.path, lh.lineNo, opts.contextBefore,
                                          opts.contextAfter, forced, nullptr, &cache);
        windows->set(fmtInt(lh.lineNo), windowToJson(w));
    }
    o->set("expanded_lines", expanded);
    o->set("windows", windows);
    return o;
}

}  // namespace

std::string buildJsonPayload(const SearchOptions& opts, const SearchStats& stats,
                             const std::vector<FileHit>& hits, int maxHits, int top) {
    json::Ptr root = json::Value::makeObject();
    root->set("root", json::Value::makeString(opts.root));
    root->set("query", json::Value::makeString(opts.query));
    root->set("mode", json::Value::makeString(opts.describe()));

    json::Ptr options = json::Value::makeObject();
    options->set("context_before", json::Value::makeInt(opts.contextBefore));
    options->set("context_after", json::Value::makeInt(opts.contextAfter));
    json::Ptr inc = json::Value::makeArray();
    for (size_t i = 0; i < opts.includeGlobs.size(); ++i)
        inc->pushBack(json::Value::makeString(opts.includeGlobs[i]));
    options->set("include", inc);
    json::Ptr exc = json::Value::makeArray();
    for (size_t i = 0; i < opts.excludeGlobs.size(); ++i)
        exc->pushBack(json::Value::makeString(opts.excludeGlobs[i]));
    options->set("exclude", exc);
    options->set("recursive", json::Value::makeBool(opts.recursive));
    root->set("options", options);

    json::Ptr s = json::Value::makeObject();
    s->set("files_scanned", json::Value::makeInt(stats.filesScanned));
    s->set("files_matched", json::Value::makeInt(stats.filesMatched));
    s->set("occurrences", json::Value::makeInt(stats.occurrences));
    s->set("matched_lines", json::Value::makeInt(stats.matchedLines));
    s->set("bytes_read", json::Value::makeInt(stats.bytesRead));
    // round(x, 3)：先四舍五入到 3 位小数再按 Double 写出
    double elapsed = stats.elapsedS;
    elapsed = static_cast<double>(static_cast<long long>(elapsed * 1000.0 + (elapsed >= 0 ? 0.5 : -0.5))) / 1000.0;
    s->set("elapsed_s", json::Value::makeDouble(elapsed));
    s->set("skipped", json::Value::makeInt(stats.skipped));
    json::Ptr errs = json::Value::makeArray();
    for (size_t i = 0; i < stats.errors.size(); ++i) {
        json::Ptr one = json::Value::makeObject();
        one->set("path", json::Value::makeString(stats.errors[i].first));
        one->set("error", json::Value::makeString(stats.errors[i].second));
        errs->pushBack(one);
    }
    s->set("errors", errs);
    s->set("cancelled", json::Value::makeBool(stats.cancelled));
    s->set("limit_reached", json::Value::makeBool(stats.limitReached));
    root->set("stats", s);

    size_t count = hits.size();
    if (top > 0 && static_cast<size_t>(top) < count) count = static_cast<size_t>(top);
    json::Ptr files = json::Value::makeArray();
    for (size_t i = 0; i < count; ++i) files->pushBack(fileToJson(hits[i], opts, maxHits));
    root->set("files", files);
    return json::dumpWithTrailingNewline(root, 2);
}

// ---------------------------------------------------------------- 文本输出

int runCli(const CliArgs& args) {
    if (args.root.empty() || !isDirectory(path::abspath(args.root))) {
        err("错误：目录不存在 —— " + args.root + "（用 --root 指定搜索目录）\n");
        return 2;
    }
    if (args.query.empty()) {
        err("错误：缺少搜索内容 —— 用 --query 指定字符串\n");
        return 2;
    }
    SearchOptions opts = optionsFromArgs(args);
    SearchEngine engine;
    std::string error;
    if (!SearchEngine::create(opts, error, engine)) {
        err("错误：" + error + "\n");
        return 2;
    }

    std::vector<FileHit> hits;
    std::atomic<bool> cancel(false);
    SearchStats stats = engine.search(
        [&](const FileHit& h) { hits.push_back(h); }, nullptr, &cancel);

    // 与 Python 一样按 (-occurrences, path.lower()) 稳定排序
    std::stable_sort(hits.begin(), hits.end(), [](const FileHit& a, const FileHit& b) {
        if (a.occurrences != b.occurrences) return a.occurrences > b.occurrences;
        std::string pa = utf8Lower(a.path), pb = utf8Lower(b.path);
        return pa < pb;
    });

    if (args.json) {
        out(buildJsonPayload(opts, stats, hits, args.maxHits, args.top));
        return 0;
    }

    // 差分比对时把耗时固定为 0，让文本汇总行也可比
    if (!path::getEnv("SF_FIXED_TIME").empty()) stats.elapsedS = 0.0;

    std::string bar;
    for (int i = 0; i < 78; ++i) bar += "─";
    std::string buf;
    buf += bar + "\n";
    buf += "目录  : " + opts.root + "\n";
    buf += "关键字: '" + opts.query + "'   模式: " + opts.describe() + "\n";
    if (!opts.includeGlobs.empty() || !opts.excludeGlobs.empty()) {
        buf += "过滤  : include=[" + joinStrings(opts.includeGlobs, ", ") + "]  exclude=[" +
               joinStrings(opts.excludeGlobs, ", ") + "]\n";
    }
    buf += bar + "\n";

    if (hits.empty())
        buf += "未找到匹配（已扫描 " + fmtInt(stats.filesScanned) + " 个文件）\n";

    size_t count = hits.size();
    if (args.top > 0 && static_cast<size_t>(args.top) < count) count = static_cast<size_t>(args.top);
    text::TextCache cache(1);
    const std::string* forced = opts.encoding.empty() ? nullptr : &opts.encoding;
    int maxHits = args.maxHits < 1 ? 1 : args.maxHits;
    for (size_t i = 0; i < count; ++i) {
        const FileHit& hit = hits[i];
        std::string rel = path::relpath(hit.path, opts.root);
        buf += "\n◆ " + rel + "    匹配 " + fmtInt(hit.occurrences) + " 处 / " +
               fmtInt(hit.hitLines()) + " 行   [" + hit.encoding + "]\n";
        size_t shown = hit.hits.size() < static_cast<size_t>(maxHits) ? hit.hits.size()
                                                                     : static_cast<size_t>(maxHits);
        for (size_t k = 0; k < shown; ++k) {
            const LineHit& lh = hit.hits[k];
            std::string no = fmtInt(lh.lineNo);
            while (no.size() < 6) no = " " + no;  // f"{line_no:<6}" 是左对齐，这里按 Python 补齐
            // Python 用的是 "{:<6}"（左对齐），重新按左对齐来
            no = fmtInt(lh.lineNo);
            while (static_cast<int>(no.size()) < 6) no += " ";
            buf += "  ▸ 行 " + no + " ×" + fmtInt(lh.count) + "  " + lh.excerpt + "\n";
            if (!args.showContext) continue;
            text::Window w = text::readWindow(hit.path, lh.lineNo, opts.contextBefore,
                                              opts.contextAfter, forced, nullptr, &cache);
            if (!w.error.empty()) {
                buf += "      ⚠ " + w.error + "\n";
                continue;
            }
            buf += "      ┌─ 上下文 " + fmtInt(w.firstLine) + "-" + fmtInt(w.lastLine) + " / 共 " +
                   fmtInt(w.totalLines) + " 行\n";
            for (size_t j = 0; j < w.lines.size(); ++j) {
                std::string num = fmtInt(w.lines[j].first);
                while (static_cast<int>(num.size()) < 6) num = " " + num;
                buf += std::string("      ") + (w.lines[j].first == lh.lineNo ? "▶" : " ") + " " +
                       num + " | " + w.lines[j].second + "\n";
            }
        }
    }
    if (args.top > 0 && hits.size() > static_cast<size_t>(args.top))
        buf += "\n… 另有 " + fmtInt(static_cast<int64_t>(hits.size() - static_cast<size_t>(args.top))) +
               " 个匹配文件未显示（--top 0 显示全部）\n";

    buf += "\n" + bar + "\n";
    buf += "结果：" + fmtInt(stats.filesMatched) + " 个文件匹配，共 " + fmtInt(stats.occurrences) +
           " 处，" + fmtInt(stats.matchedLines) + " 行（扫描 " + fmtInt(stats.filesScanned) +
           " 个文件，" + fmtFixed(stats.bytesRead / 1048576.0, 1) + " MB，" +
           fmtFixed(stats.elapsedS, 2) + "s）\n";
    if (stats.skipped)
        buf += "跳过：" + fmtInt(stats.skipped) + " 个文件（二进制/空/超大）\n";
    if (!stats.errors.empty()) {
        buf += "警告 " + fmtInt(static_cast<int64_t>(stats.errors.size())) + " 条：\n";
        for (size_t i = 0; i < stats.errors.size() && i < 5; ++i)
            buf += "   · " + stats.errors[i].first + ": " + stats.errors[i].second + "\n";
    }
    if (stats.limitReached)
        buf += "已触达 --max-files=" + fmtInt(opts.maxFiles) + " 上限\n";
    out(buf);
    return 0;
}

}  // namespace sf

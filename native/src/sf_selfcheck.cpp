// sf_selfcheck.cpp —— `StrFind.exe --selfcheck`：让产物自己证明能跑。
//
// 单文件/exe 最容易出的问题是"能启动但一用就崩"。这里在当前这个可执行体里真跑一遍
//   1. 引擎搜索（含中文文件名与中文编码）
//   2. 界面能否创建
// 全通过退出码 0；--selfcheck-json <路径> 边跑边落盘，失败时能看出卡在哪一项。
#include "sf_cli.h"

#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

#include "sf_engine.h"
#include "sf_gui.h"
#include "sf_json.h"
#include "sf_models.h"
#include "sf_util.h"
#include "sf_version.h"

namespace sf {
namespace {

// 临时工作区：优先当前目录（受限环境里 %TEMP% 常不可写），退到系统临时目录
std::string workRoot() {
    std::string bases[2];
    bases[0] = path::currentDir();
    bases[1] = path::tempDir();
    for (int i = 0; i < 2; ++i) {
        if (bases[i].empty()) continue;
        std::string cand = path::join(bases[i], ".strfind-selfcheck");
        std::string probe = path::join(cand, "probe.txt");
        std::string err;
        if (!ensureDirectory(cand, err)) continue;
        if (writeFileText(probe, "ok", err)) {
            removeFile(probe);
            return cand;
        }
    }
    return "";
}

struct Report {
    json::Ptr root;
    std::string path;
    std::vector<json::Ptr> checks;

    void dump() {
        if (path.empty()) return;
        std::string err;
        writeFileText(path, json::dumpWithTrailingNewline(root, 2), err);
    }
};

bool checkEngine(std::string& detail) {
    std::string work = workRoot();
    if (work.empty()) {
        detail = "找不到可写的临时目录";
        return false;
    }
    // 中文文件名 + UTF-8 中文内容 + GBK 中文内容，三种编码一起验
    std::string a = path::join(work, "样本 文件.txt");
    std::string b = path::join(work, "gbk样本.txt");
    std::string err;
    bool ok = writeFileText(a, "第一行 TODO 待办\n中文 TODO 第二处\n没有关键字\n", err);
    std::string gbk;
    {
        // 样本里刻意放两处"需要修复"，让 occurrences==2 这个断言真的有判别力
        std::wstring w = utf8ToUtf16("旧版文档：需要修复这行\n这里需要修复两处\n");
        int n = ::WideCharToMultiByte(54936, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0,
                                      nullptr, nullptr);
        if (n <= 0) return false;
        gbk.resize(static_cast<size_t>(n));
        ::WideCharToMultiByte(54936, 0, w.c_str(), static_cast<int>(w.size()), &gbk[0], n, nullptr,
                              nullptr);
    }
    ok = ok && writeFileText(b, gbk, err);
    if (!ok) {
        detail = "写样本失败：" + err;
        removeTree(work);
        return false;
    }

    SearchOptions opts;
    opts.root = work;
    opts.query = "TODO";
    SearchEngine engine;
    std::string e;
    if (!SearchEngine::create(opts, e, engine)) {
        detail = e;
        removeTree(work);
        return false;
    }
    std::vector<FileHit> hits;
    SearchStats st = engine.search(
        [&](const FileHit& h) { hits.push_back(h); }, nullptr, nullptr);
    removeTree(work);
    if (st.occurrences != 2 || st.filesMatched != 1) {
        detail = "搜索结果不对：occurrences=" + fmtInt(st.occurrences) +
                 " files_matched=" + fmtInt(st.filesMatched);
        return false;
    }

    // GBK 中文检索
    SearchOptions o2;
    o2.root = workRoot();
    std::string w2 = workRoot();
    if (w2.empty()) {
        detail = "找不到可写的临时目录";
        return false;
    }
    o2.root = w2;
    o2.query = "需要修复";
    writeFileText(path::join(w2, "g.txt"), gbk, err);
    SearchEngine e2;
    std::string e2err;
    if (!SearchEngine::create(o2, e2err, e2)) {
        detail = e2err;
        removeTree(w2);
        return false;
    }
    std::vector<FileHit> h2;
    SearchStats s2 = e2.search([&](const FileHit& h) { h2.push_back(h); }, nullptr, nullptr);
    bool gbkOk = s2.filesMatched == 1 && !h2.empty() && h2[0].encoding == "gb18030" &&
                 h2[0].occurrences == 2;
    removeTree(w2);
    if (!gbkOk) {
        detail = "GBK 中文检索不对：matched=" + fmtInt(s2.filesMatched);
        return false;
    }
    detail = "2 处 / 1 文件；GBK 中文检索正常（编码 " + std::string("gb18030") + "）";
    return true;
}

bool checkGui(std::string& detail) {
    bool ok = guiAvailable();
    detail = ok ? "可以创建窗口与控件" : "无法创建窗口（服务会话 / 无桌面？）——CLI 仍可用";
    return ok;
}

}  // namespace

int runSelfCheck(const CliArgs& args) {
    Report rep;
    rep.path = args.selfcheckJson;
    rep.root = json::Value::makeObject();
    rep.root->set("ok", json::Value::makeBool(true));
    rep.root->set("version", json::Value::makeString(SF_VERSION_STRING));
    rep.root->set("native", json::Value::makeBool(true));
    rep.root->set("arch", json::Value::makeString(sizeof(void*) == 8 ? "x64" : "x86"));
    wchar_t mod[MAX_PATH] = {0};
    ::GetModuleFileNameW(nullptr, mod, MAX_PATH);
    rep.root->set("argv0", json::Value::makeString(utf16ToUtf8(mod)));
    json::Ptr checks = json::Value::makeArray();
    rep.root->set("checks", checks);

    struct Item {
        const char* name;
        bool (*fn)(std::string&);
    };
    Item items[] = {
        {"引擎搜索（含中文名文件与中文编码）", checkEngine},
        {"界面可用性", checkGui},
    };
    bool allOk = true;
    for (size_t i = 0; i < sizeof(items) / sizeof(items[0]); ++i) {
        json::Ptr one = json::Value::makeObject();
        one->set("name", json::Value::makeString(items[i].name));
        one->set("ok", json::Value::makeBool(false));
        one->set("detail", json::Value::makeString("运行中…"));
        checks->pushBack(one);
        rep.root->set("ok", json::Value::makeBool(allOk));
        rep.dump();
        std::string detail;
        bool ok = false;
        try {
            ok = items[i].fn(detail);
        } catch (...) {
            ok = false;
            detail = "抛出未知异常";
        }
        if (!ok && std::string(items[i].name) != "界面可用性") allOk = false;
        if (!ok) rep.root->set("ok", json::Value::makeBool(allOk));
        one->set("ok", json::Value::makeBool(ok));
        one->set("detail", json::Value::makeString(detail));
        rep.dump();
    }
    rep.root->set("ok", json::Value::makeBool(allOk));
    rep.dump();
    std::string text = json::dumpWithTrailingNewline(rep.root, 2);
    DWORD kind = ::GetFileType(::GetStdHandle(STD_OUTPUT_HANDLE));
    if (kind != FILE_TYPE_UNKNOWN) {
        HANDLE h = ::GetStdHandle(STD_OUTPUT_HANDLE);
        ::SetConsoleOutputCP(65001);
        DWORD off = 0;
        while (off < text.size()) {
            DWORD wr = 0;
            if (!::WriteFile(h, text.data() + off, static_cast<DWORD>(text.size() - off), &wr,
                             nullptr) || wr == 0)
                break;
            off += wr;
        }
    }
    return allOk ? 0 : 1;
}

}  // namespace sf

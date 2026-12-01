// test_main.cpp —— StrFind 原生（C++17）核心逻辑的单元测试。
//
// 对应 Python 侧 tests/test_textutil.py、tests/test_engine.py、tests/test_opener.py、
// tests/test_config.py 的断言，用于在**没有 Python** 的机器上验证 exe 的核心逻辑。
//
// 约定：
//   * 每个用例一个函数，注册到 g_cases 表里逐个执行；每个用例独立 try/catch，
//     异常记为失败并继续跑后面的用例。
//   * CHECK / CHECK_EQ 记录失败；CHECK_SPEC 记录"任务书给定的期望与实现现状的冲突"，
//     单独计数、单独列出，不为了让测试变绿而放宽断言。
//   * 结尾打印 SUMMARY: P passed / F failed，退出码 = 失败数。
//   * 所有临时目录在退出前删除。
//
// 源码约束（工程要求）：不出现十六进制转义与 NUL 字符字面量；字节一律用 (char)0xNN 或数值；
// Windows 路径在字面量里写 "\\"；文件以 UTF-8 保存并用 /utf-8 编译。
#include <windows.h>
#include <psapi.h>  // K32GetProcessMemoryInfo 的声明（实现在 kernel32）

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "sf_util.h"
#include "sf_text.h"
#include "sf_models.h"
#include "sf_regex.h"
#include "sf_engine.h"
#include "sf_json.h"
#include "sf_config.h"
#include "sf_opener.h"

// ------------------------------------------------------------------ 极简测试框架
namespace {

int g_passed = 0;
int g_failed = 0;
int g_specDiff = 0;
std::vector<std::string> g_failedList;
std::vector<std::string> g_specList;
std::string g_case = "<none>";

template <class T>
std::string show(const T& v) {
    std::ostringstream os;
    os << v;
    return os.str();
}

std::string showBytes(const std::string& s) {
    static const char* kHex = "0123456789abcdef";
    std::string out = "\"";
    for (size_t i = 0; i < s.size() && i < 60; ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c >= 0x20 && c < 0x7F) {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('<');
            out.push_back(kHex[(c >> 4) & 0xF]);
            out.push_back(kHex[c & 0xF]);
            out.push_back('>');
        }
    }
    if (s.size() > 60) out += "...";
    out.push_back('"');
    return out;
}

std::string setJoin(const std::set<std::string>& s) {
    std::string out;
    for (std::set<std::string>::const_iterator it = s.begin(); it != s.end(); ++it) {
        if (!out.empty()) out += " | ";
        out += *it;
    }
    return out;
}

void reportFail(int line, const std::string& msg) {
    ++g_failed;
    std::string item = g_case + " (line " + std::to_string(line) + "): " + msg;
    g_failedList.push_back(item);
    std::printf("  FAIL %s\n", item.c_str());
    std::fflush(stdout);
}

void reportSpec(int line, const std::string& msg) {
    ++g_specDiff;
    std::string item = g_case + " (line " + std::to_string(line) + "): " + msg;
    g_specList.push_back(item);
    std::printf("  SPEC-DIFF %s\n", item.c_str());
    std::fflush(stdout);
}

void checkTrue(bool cond, const char* expr, int line) {
    if (cond) {
        ++g_passed;
        return;
    }
    reportFail(line, std::string("CHECK(") + expr + ") 为假");
}

template <class A, class B>
void checkEq(const A& got, const B& want, const char* ea, const char* eb, int line) {
    if (got == want) {
        ++g_passed;
        return;
    }
    reportFail(line, std::string("CHECK_EQ(") + ea + ", " + eb + ") got=" + show(got) +
                          " want=" + show(want));
}

template <class A, class B>
void checkEqStr(const A& got, const B& want, const char* ea, const char* eb, int line) {
    if (got == want) {
        ++g_passed;
        return;
    }
    reportFail(line, std::string("CHECK_EQ(") + ea + ", " + eb + ") got=" +
                          showBytes(std::string(got)) + " want=" +
                          showBytes(std::string(want)));
}

// 任务书给定的期望值：与实现不符时**不放宽**，只单独记为"发现的不一致"。
void checkSpec(bool cond, const char* expr, const char* note, int line) {
    if (cond) {
        ++g_passed;
        return;
    }
    reportSpec(line, std::string("任务书期望 ") + note + " 但实测不满足：CHECK(" + expr + ")");
}

#define CHECK(cond) checkTrue(static_cast<bool>(cond), #cond, __LINE__)
#define CHECK_EQ(a, b) checkEq((a), (b), #a, #b, __LINE__)
#define CHECK_STREQ(a, b) checkEqStr((a), (b), #a, #b, __LINE__)
#define CHECK_SPEC(cond, note) checkSpec(static_cast<bool>(cond), #cond, note, __LINE__)

struct TestCase {
    const char* name;
    void (*fn)();
};
std::vector<TestCase> g_cases;

void add(const char* name, void (*fn)()) { g_cases.push_back(TestCase{name, fn}); }

// ------------------------------------------------------------------ 测试用临时目录
std::string g_root;  // 本次运行的临时根目录

std::string P(const std::string& rel) { return sf::path::join(g_root, rel); }

void t_mkdir(const std::string& full) {
    std::string err;
    if (!sf::ensureDirectory(full, err))
        throw std::runtime_error("ensureDirectory 失败: " + full + " / " + err);
}

void t_write(const std::string& rel, const std::string& data) {
    std::string full = P(rel);
    std::string err;
    t_mkdir(sf::path::dirname(full));
    if (!sf::writeFileText(full, data, err))
        throw std::runtime_error("writeFileText 失败: " + full + " / " + err);
}

std::string t_read(const std::string& rel) {
    std::string out;
    if (!sf::readWholeFile(P(rel), out)) throw std::runtime_error("readWholeFile 失败: " + rel);
    return out;
}

std::string t_join(const std::string& a, const std::string& b) { return sf::path::join(a, b); }

// -------------------------------------------------- 造各种编码的字节（不依赖 Python）
std::string bytesOf(const std::vector<int>& vals) {
    std::string s;
    for (size_t i = 0; i < vals.size(); ++i) s.push_back(static_cast<char>(vals[i] & 0xFF));
    return s;
}

// UTF-16LE 裸字节（Windows 的 wchar_t 即 UTF-16LE）
std::string toUtf16LeBytes(const std::string& utf8) {
    std::wstring w = sf::utf8ToUtf16(utf8);
    std::string s;
    for (size_t i = 0; i < w.size(); ++i) {
        uint16_t u = static_cast<uint16_t>(w[i]);
        s.push_back(static_cast<char>(u & 0xFF));
        s.push_back(static_cast<char>((u >> 8) & 0xFF));
    }
    return s;
}

std::string swapBytes(const std::string& in) {
    std::string s;
    for (size_t i = 0; i + 1 < in.size(); i += 2) {
        s.push_back(in[i + 1]);
        s.push_back(in[i]);
    }
    return s;
}

std::string toUtf32LeBytes(const std::string& utf8) {
    std::u32string u = sf::utf8ToU32(utf8);
    std::string s;
    for (size_t i = 0; i < u.size(); ++i) {
        uint32_t cp = static_cast<uint32_t>(u[i]);
        s.push_back(static_cast<char>(cp & 0xFF));
        s.push_back(static_cast<char>((cp >> 8) & 0xFF));
        s.push_back(static_cast<char>((cp >> 16) & 0xFF));
        s.push_back(static_cast<char>((cp >> 24) & 0xFF));
    }
    return s;
}

// Windows 代码页编码（gb18030=54936 / gbk=936）
std::string toCodePageBytes(const std::string& utf8, UINT cp) {
    std::wstring w = sf::utf8ToUtf16(utf8);
    int n = ::WideCharToMultiByte(cp, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr,
                                  nullptr);
    if (n <= 0) throw std::runtime_error("WideCharToMultiByte 失败 cp=" + std::to_string(cp));
    std::string out(static_cast<size_t>(n), static_cast<char>(32));
    int m = ::WideCharToMultiByte(cp, 0, w.c_str(), static_cast<int>(w.size()), &out[0], n, nullptr,
                                  nullptr);
    if (m <= 0) throw std::runtime_error("WideCharToMultiByte(2) 失败");
    return out;
}

std::string bom8() { return bytesOf({0xEF, 0xBB, 0xBF}); }
std::string bom16Le() { return bytesOf({0xFF, 0xFE}); }
std::string bom16Be() { return bytesOf({0xFE, 0xFF}); }
std::string bom32Le() { return bytesOf({0xFF, 0xFE, 0x00, 0x00}); }

std::string u32len(const std::string& utf8) { return std::to_string(sf::utf8Length(utf8)); }

// 便于书写的中文常量（源码即 UTF-8）
const char* CN_ZHONGWEN = "中文";
const char* CN_XU_YAO_XIU_FU = "需要修复";

}  // namespace

// ==================================================================== A. 文本层
namespace {

// ---- A1 sniffIsBinary
void a_sniff_basic() {
    CHECK_EQ(sf::text::sniffIsBinary(std::string()), false);
    std::string nul = std::string("hello") + static_cast<char>(0) + "world";
    CHECK_EQ(sf::text::sniffIsBinary(nul), true);
    CHECK_EQ(sf::text::sniffIsBinary(std::string(CN_ZHONGWEN) + " abc\r\n\ttab"), false);
    std::string ctrl;
    for (int rep = 0; rep < 20; ++rep)
        for (int b = 1; b < 32; ++b) ctrl.push_back(static_cast<char>(b));
    CHECK_EQ(sf::text::sniffIsBinary(ctrl), true);
}

void a_sniff_utf16() {
    // UTF-16 里 ASCII 字符带 NUL 高位字节，不能因此判二进制
    std::string withBom = bom16Le() + toUtf16LeBytes("UTF16 TODO here");
    CHECK_EQ(sf::text::sniffIsBinary(withBom), false);
    std::string noBom = toUtf16LeBytes("UTF16 TODO here");
    CHECK(sf::text::sniffIsBinary(noBom) == false);  // 无 BOM 也要认出 UTF-16
    std::string realBin =
        bytesOf({0x7F, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x00, 0x00, 0x04, 0x05, 0x00, 0x06,
                 0x07, 0x00, 0x08});
    CHECK_EQ(sf::text::sniffIsBinary(realBin), true);
}

// ---- A2 decodeBytes 的编码标签
void a_decode_labels() {
    std::string text, enc;

    sf::text::decodeBytes(std::string(CN_ZHONGWEN) + " TODO", nullptr, text, enc);
    CHECK_STREQ(enc, "utf-8");
    CHECK_STREQ(text, std::string(CN_ZHONGWEN) + " TODO");

    sf::text::decodeBytes(bom8() + std::string(CN_ZHONGWEN), nullptr, text, enc);
    CHECK_STREQ(enc, "utf-8-sig");
    CHECK_STREQ(text, CN_ZHONGWEN);
    CHECK(sf::utf8Length(text) == 2);

    sf::text::decodeBytes(bom16Le() + toUtf16LeBytes(CN_ZHONGWEN), nullptr, text, enc);
    CHECK_STREQ(enc, "utf-16-le");
    CHECK_STREQ(text, CN_ZHONGWEN);

    sf::text::decodeBytes(bom16Be() + swapBytes(toUtf16LeBytes(CN_ZHONGWEN)), nullptr, text, enc);
    CHECK_STREQ(enc, "utf-16-be");
    CHECK_STREQ(text, CN_ZHONGWEN);

    // UTF-32-LE 的 BOM 以 UTF-16-LE 的 BOM 开头，必须优先判 UTF-32
    sf::text::decodeBytes(bom32Le() + toUtf32LeBytes(CN_ZHONGWEN), nullptr, text, enc);
    CHECK_STREQ(enc, "utf-32-le");
    CHECK_STREQ(text, CN_ZHONGWEN);

    std::string gb = toCodePageBytes("旧版文档：需要修复这行", 54936);
    sf::text::decodeBytes(gb, nullptr, text, enc);
    CHECK_STREQ(enc, "gb18030");
    CHECK_STREQ(text, "旧版文档：需要修复这行");

    sf::text::decodeBytes(bytesOf({0x61, 0x62, 0x63, 0x81, 0x21}), nullptr, text, enc);
    CHECK(sf::endsWith(enc, "?"));
    CHECK(text.find("abc") != std::string::npos);
}

void a_decode_forced() {
    std::string text, enc;
    std::string gb = toCodePageBytes(CN_ZHONGWEN, 54936);
    std::string forcedGbk = "gbk";
    sf::text::decodeBytes(gb, &forcedGbk, text, enc);
    CHECK_STREQ(text, CN_ZHONGWEN);
    CHECK_STREQ(enc, "gbk");  // forced 成功时标签**原样**返回

    std::string forcedUtf8 = "utf-8";
    sf::text::decodeBytes(gb, &forcedUtf8, text, enc);
    CHECK(enc != "utf-8");  // 解码失败 → 回退自动探测
    CHECK_STREQ(text, CN_ZHONGWEN);

    std::string bogus = "not-a-codec";
    sf::text::decodeBytes("hello", &bogus, text, enc);
    CHECK_STREQ(text, "hello");
}

// ---- A3 splitLines
void a_split_lines() {
    std::vector<std::string> v = sf::text::splitLines("a\r\nb\rc\n");
    CHECK_EQ(v.size(), static_cast<size_t>(3));
    if (v.size() == 3) {
        CHECK_STREQ(v[0], "a");
        CHECK_STREQ(v[1], "b");
        CHECK_STREQ(v[2], "c");
    }
    v = sf::text::splitLines("a\nb\n");
    CHECK_EQ(v.size(), static_cast<size_t>(2));
    v = sf::text::splitLines("");
    CHECK_EQ(v.size(), static_cast<size_t>(0));
    // U+000B / U+2028 不拆行（行号与主流编辑器一致）
    std::string odd =
        std::string("a") + static_cast<char>(11) + "b" + bytesOf({0xE2, 0x80, 0xA8}) + "c";
    v = sf::text::splitLines(odd);
    CHECK_EQ(v.size(), static_cast<size_t>(1));
    if (!v.empty()) CHECK_STREQ(v[0], odd);
    v = sf::text::splitLines("a\n\nb");
    CHECK_EQ(v.size(), static_cast<size_t>(3));
    if (v.size() == 3) {
        CHECK_STREQ(v[0], "a");
        CHECK_STREQ(v[1], "");
        CHECK_STREQ(v[2], "b");
    }
}

// ---- A4 readWindow
void a_window_basic() {
    std::string all;
    for (int i = 1; i <= 100; ++i) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "L%03d\n", i);
        all += buf;
    }
    t_write("win\\mid.txt", all);
    sf::text::Window w = sf::text::readWindow(P("win\\mid.txt"), 50);
    CHECK(w.ok());
    CHECK_EQ(w.firstLine, 40);
    CHECK_EQ(w.lastLine, 60);
    CHECK_EQ(w.lines.size(), static_cast<size_t>(21));
    if (!w.lines.empty()) {
        CHECK_EQ(w.lines[0].first, 40);
        CHECK_STREQ(w.lines[0].second, "L040");
    }
    CHECK_EQ(w.centerLine, 50);
    CHECK_EQ(w.totalLines, 100);
}

void a_window_clips() {
    t_write("win\\top.txt", "A\nB\nC\nD\n");
    sf::text::Window w = sf::text::readWindow(P("win\\top.txt"), 1, 10, 2);
    CHECK_EQ(w.firstLine, 1);
    CHECK_EQ(w.lastLine, 3);

    std::string tail;
    for (int i = 1; i <= 12; ++i) tail += std::to_string(i) + "\n";
    t_write("win\\tail.txt", tail);
    w = sf::text::readWindow(P("win\\tail.txt"), 12, 10, 10);
    CHECK_EQ(w.firstLine, 2);
    CHECK_EQ(w.lastLine, 12);

    t_write("win\\zero.txt", "a\nb\nc\n");
    w = sf::text::readWindow(P("win\\zero.txt"), 2, 0, 0);
    CHECK_EQ(w.lines.size(), static_cast<size_t>(1));
    if (w.lines.size() == 1) {
        CHECK_EQ(w.lines[0].first, 2);
        CHECK_STREQ(w.lines[0].second, "b");
    }

    std::string many;
    for (int i = 1; i <= 100; ++i) many += std::to_string(i) + "\n";
    t_write("win\\custom.txt", many);
    w = sf::text::readWindow(P("win\\custom.txt"), 50, 3, 1);
    CHECK_EQ(w.firstLine, 47);
    CHECK_EQ(w.lastLine, 51);
}

void a_window_quirks() {
    // center 越界：first_line 用未夹取的 center 计算 → 窗口为空（参照实现的既有行为）
    t_write("win\\clamp.txt", "a\nb\nc\n");
    sf::text::Window w = sf::text::readWindow(P("win\\clamp.txt"), 999);
    CHECK_EQ(w.centerLine, 3);
    CHECK_EQ(w.lastLine, 3);
    CHECK_EQ(w.firstLine, 989);
    CHECK_EQ(w.lines.size(), static_cast<size_t>(0));

    // 超长行截断
    t_write("win\\long.txt", std::string(5000, 'x') + "\n");
    w = sf::text::readWindow(P("win\\long.txt"), 1);
    CHECK(!w.lines.empty());
    if (!w.lines.empty()) {
        const std::string& line = w.lines[0].second;
        CHECK(line.find("行已截断") != std::string::npos);
        CHECK(sf::utf8Length(line) <= 2040);
    }
}

void a_window_errors() {
    sf::text::Window w = sf::text::readWindow(P("win\\nope.txt"), 1);
    CHECK(!w.ok());
    CHECK(w.error.find("不存在") != std::string::npos);

    t_write("win\\empty.txt", "");
    w = sf::text::readWindow(P("win\\empty.txt"), 1);
    CHECK_EQ(w.totalLines, 0);

    std::string big;
    for (int i = 0; i < 5000; ++i) big += "line\n";
    t_write("win\\big.txt", big);
    int64_t cap = 200;
    w = sf::text::readWindow(P("win\\big.txt"), 3, 10, 10, nullptr, &cap);
    CHECK_EQ(w.truncated, true);
    CHECK(w.totalLines < 5000);

    t_write("win\\crlf.txt", "a\r\nb\r\nc\r\n");
    w = sf::text::readWindow(P("win\\crlf.txt"), 2, 1, 1);
    CHECK_EQ(w.lines.size(), static_cast<size_t>(3));
    if (w.lines.size() == 3) {
        CHECK_EQ(w.lines[0].first, 1);
        CHECK_EQ(w.lines[1].first, 2);
        CHECK_EQ(w.lines[2].first, 3);
        CHECK_STREQ(w.lines[0].second, "a");
        CHECK_STREQ(w.lines[1].second, "b");
        CHECK_STREQ(w.lines[2].second, "c");
    }
}

}  // namespace

// ==================================================================== B. 匹配器
namespace {

struct Count {
    int occ;
    int lines;
};

Count countOver(const sf::Matcher& m, const std::vector<std::string>& lines) {
    Count c = {0, 0};
    for (size_t i = 0; i < lines.size(); ++i) {
        std::u32string u = sf::utf8ToU32(lines[i]);
        int n = 0;
        m.finditer(u, [&n](size_t, size_t) { ++n; });
        c.occ += n;
        if (n > 0) ++c.lines;
    }
    return c;
}

Count countOne(const sf::Matcher& m, const std::string& line) {
    return countOver(m, std::vector<std::string>{line});
}

// 构造匹配器；失败直接抛异常（用例级 catch 会把它记为失败）
sf::Matcher mustBuild(const std::string& query, bool useRegex, bool wholeWord, bool caseSensitive) {
    sf::Matcher m;
    std::string err;
    if (!sf::Matcher::build(query, useRegex, wholeWord, caseSensitive, m, err))
        throw std::runtime_error("Matcher::build 失败: " + query + " / " + err);
    return m;
}

// 非致命版本：build 失败时不抛异常，把 error 交回调用点报告（免得一个坏模式拖垮整个用例）
struct Probe {
    bool built;
    std::string error;
    Count count;
};

Probe probeOver(const std::string& query, bool useRegex, bool wholeWord, bool caseSensitive,
                const std::vector<std::string>& lines) {
    Probe p;
    p.built = false;
    p.count = Count{0, 0};
    sf::Matcher m;
    if (!sf::Matcher::build(query, useRegex, wholeWord, caseSensitive, m, p.error)) return p;
    p.built = true;
    p.count = countOver(m, lines);
    return p;
}

// "(s,e) (s,e) …"：断言**跨度**而不只是次数，零宽断言只数次数会漏掉 bug
std::string spansOf(const std::string& query, const std::string& text, bool useRegex,
                    bool wholeWord, bool caseSensitive, std::string& buildError) {
    sf::Matcher m;
    if (!sf::Matcher::build(query, useRegex, wholeWord, caseSensitive, m, buildError)) return "";
    std::string out;
    m.finditer(sf::utf8ToU32(text), [&out](size_t s, size_t e) {
        if (!out.empty()) out += " ";
        out += "(" + std::to_string(s) + "," + std::to_string(e) + ")";
    });
    if (out.empty()) out = "-";
    return out;
}

#define FAIL(msg) reportFail(__LINE__, (msg))

// ---- B1 全词三兄弟（对匹配语义最敏感的探针）
void b_whole_word_trio() {
    std::vector<std::string> lines;
    lines.push_back("cat catalog concatenate");
    lines.push_back("The cat sat.");
    lines.push_back("cat-cat CAT");

    Count c = countOver(mustBuild("cat", false, true, true), lines);
    CHECK_EQ(c.occ, 4);
    CHECK_EQ(c.lines, 3);

    c = countOver(mustBuild("cat", false, true, false), lines);
    CHECK_EQ(c.occ, 5);
    CHECK_EQ(c.lines, 3);

    c = countOver(mustBuild("cat", false, false, true), lines);
    CHECK_EQ(c.occ, 6);
    CHECK_EQ(c.lines, 3);

    // 正则模式下打开"全词"，应当与字面量全词等价：(?<!\w)(?:cat)(?!\w)
    Probe p = probeOver("cat", true, true, false, lines);
    if (!p.built) {
        FAIL("正则+全词 build(\"cat\") 失败：" + p.error +
             "（sf_regex.cpp 的全词包装拼成了 (?<\\w)…(?\\w)，两个感叹号都丢了）");
    } else {
        CHECK_EQ(p.count.occ, 5);
        CHECK_EQ(p.count.lines, 3);
    }
    // 单看纯 lookbehind 语法本身（不经 Matcher::build 的包装）
    std::string err;
    CHECK_STREQ(spansOf("(?<!\\w)cat(?!\\w)", "cat-cat CAT", true, false, true, err),
                err.empty() ? std::string("(0,3) (4,7)") : ("BUILD-FAIL " + err));
}

void b_whole_word_cjk() {
    // 任务书期望："中文TODO中文" 里 query=TODO 全词命中 1 次。
    // Python 的 \w 认为汉字是词字符，(?<!\w)TODO(?!\w) 实测**匹配不到**；
    // C++ 与 Python 在这里一致，所以记为一条"发现的不一致"（任务书的期望值本身不成立）。
    sf::Matcher m = mustBuild("TODO", false, true, false);
    Count c = countOne(m, std::string(CN_ZHONGWEN) + "TODO" + CN_ZHONGWEN);
    std::printf("     实测：occ=%d lines=%d（Python re 对同一串的结果也是 0）\n", c.occ, c.lines);
    CHECK_SPEC(c.occ == 1, "中文TODO中文 全词 TODO 命中 1 次");
    // 用空格隔开时两侧都是词边界，应当命中：
    c = countOne(m, std::string(CN_ZHONGWEN) + " TODO " + CN_ZHONGWEN);
    CHECK_EQ(c.occ, 1);
}

// ---- B2/B3 字面量
void b_literal_case_and_space() {
    CHECK_EQ(countOne(mustBuild("Todo", false, false, false), "TODO todo Todo").occ, 3);
    CHECK_EQ(countOne(mustBuild("Todo", false, false, true), "TODO todo Todo").occ, 1);
    CHECK_EQ(countOne(mustBuild("TODO middle", false, false, false), "TODO middle marker").occ, 1);
    // 字面量里的正则元字符不当元字符看
    CHECK_EQ(countOne(mustBuild("a.*?b", false, false, false), "axxb").occ, 0);
    CHECK_EQ(countOne(mustBuild("a.*?b", false, false, false), "pre a.*?b post").occ, 1);
}

// ---- B4 正则常用子集
void b_regex_basics() {
    std::vector<std::string> lines;
    lines.push_back("# TODO 1");
    lines.push_back("TODO 23");
    lines.push_back("TODO");
    Count c = countOver(mustBuild("TODO \\d", true, false, false), lines);
    CHECK_EQ(c.occ, 2);
    CHECK_EQ(c.lines, 2);

    CHECK_EQ(countOne(mustBuild("\\d{2,4}", true, false, false), "a1234b56").occ, 2);
    CHECK_EQ(countOne(mustBuild("[a-c]+", true, false, false), "abczzc").occ, 2);
    CHECK_EQ(countOne(mustBuild("(ab|c)+", true, false, false), "ababc c").occ, 2);
    CHECK_EQ(countOne(mustBuild("a.*?b", true, false, false), "axxb ayb").occ, 2);
    CHECK_EQ(countOne(mustBuild("a.*b", true, false, false), "axxb ayb").occ, 1);  // 贪婪
    CHECK_EQ(countOne(mustBuild("\\bword\\b", true, false, false), "word words word.").occ, 2);
    CHECK_EQ(countOne(mustBuild("^anch", true, false, false), "anchor and anchor").occ, 1);
    CHECK_EQ(countOne(mustBuild("end$", true, false, false), "line end").occ, 1);
    CHECK_EQ(countOne(mustBuild("end$", true, false, false), "end line").occ, 0);
    CHECK_EQ(countOne(mustBuild("\\s", true, false, false), "a b\tc").occ, 2);
    CHECK_EQ(countOne(mustBuild("\\W", true, false, false), "a b").occ, 1);
    CHECK_EQ(countOne(mustBuild("\\S", true, false, false), "a b").occ, 2);
    CHECK_EQ(countOne(mustBuild("[^abc]", true, false, false), "abcd").occ, 1);

    // 反向引用（Python: (ab)\1 在 "abab" 上得 (0,4)；(ab)x\1 在 "abxab" 上得 (0,5)）
    std::string e1;
    CHECK_STREQ(spansOf("(ab)\\1", "abab", true, false, true, e1),
                e1.empty() ? std::string("(0,4)") : ("BUILD-FAIL " + e1));
    std::string e2;
    CHECK_STREQ(spansOf("(ab)x\\1", "abxab", true, false, true, e2),
                e2.empty() ? std::string("(0,5)") : ("BUILD-FAIL " + e2));
    if (!e1.empty())
        FAIL("反向引用 build(\"(ab)\\1\") 失败：" + e1 +
             "（sf_regex.cpp:808 读数字时 pos_ 已指向数字、却取了 pat_[pos_-1]，读到的是反斜杠）");
}

void b_regex_lookaround() {
    // 断言**跨度**：lookaround 必须是零宽（除它自身消耗的那部分之外不能吃掉断言内容）。
    // 期望值全部来自 Python 3.12 re.finditer 的实测结果。
    struct Case {
        const char* pat;
        const char* text;
        const char* want;
    };
    Case cases[] = {
        {"x(?=y)", "xy xz", "(0,1)"},
        {"x(?!y)", "xy xz", "(3,4)"},
        {"(?=x)", "axxb", "(1,1) (2,2)"},
        {"(?!x)", "axxb", "(0,0) (3,3) (4,4)"},
        {"(?<=x)", "axxb", "(2,2) (3,3)"},
        {"(?<!x)", "axxb", "(0,0) (1,1) (4,4)"},
        {"(?<=\\$)\\d+", "cost $120 and $3", "(6,9) (15,16)"},
        {"(?<!\\$)\\d+", "cost $120 and 3", "(7,9) (14,15)"},
        {"a(?=b)c", "ac abc", "-"},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        std::string err;
        std::string got = spansOf(cases[i].pat, cases[i].text, true, false, true, err);
        if (!err.empty()) {
            FAIL(std::string("lookaround build(\"") + cases[i].pat + "\") 失败：" + err);
            continue;
        }
        CHECK_STREQ(got, cases[i].want);
    }
}

// ---- B5 空匹配前进语义
void b_regex_empty_match() {
    std::vector<size_t> at;
    sf::Matcher m = mustBuild("x*", true, false, false);
    m.finditer(sf::utf8ToU32("ab"), [&at](size_t s, size_t e) {
        at.push_back(s);
        at.push_back(e);
    });
    CHECK_EQ(at.size(), static_cast<size_t>(6));  // 3 个空匹配：0、1、2
    if (at.size() == 6) {
        CHECK_EQ(at[0], static_cast<size_t>(0));
        CHECK_EQ(at[2], static_cast<size_t>(1));
        CHECK_EQ(at[4], static_cast<size_t>(2));
    }
    at.clear();
    m = mustBuild("\\d", true, false, false);
    m.finditer(sf::utf8ToU32("a12b3"), [&at](size_t s, size_t) { at.push_back(s); });
    CHECK_EQ(at.size(), static_cast<size_t>(3));
}

// ---- B6 非法正则 / 空关键字
void b_regex_invalid() {
    const char* bad[] = {"TODO(", "[a-", "(?(1)a)", "(?<=a*)b", "\\q"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        sf::Matcher m;
        std::string err;
        bool ok = sf::Matcher::build(bad[i], true, false, false, m, err);
        CHECK_EQ(ok, false);
        CHECK(!err.empty());
    }
    sf::Matcher m;
    std::string err;
    CHECK_EQ(sf::Matcher::build("", false, false, false, m, err), false);
    CHECK_STREQ(err, "请输入要搜索的内容");
}

// ---- B7 非 ASCII 的大小写折叠与 \w
void b_regex_unicode() {
    CHECK_EQ(countOne(mustBuild("Ä", false, false, false), "ÄÖ").occ, 1);
    CHECK_EQ(countOne(mustBuild("ä", false, false, true), "ÄÖ").occ, 0);
    CHECK_EQ(countOne(mustBuild("^中文$", true, false, false), std::string(CN_ZHONGWEN)).occ, 1);
    CHECK_EQ(countOne(mustBuild("^\\w+$", true, false, false), std::string(CN_ZHONGWEN)).occ, 1);
}

}  // namespace

// ==================================================================== C. 引擎
namespace {

std::string g_tree;  // 引擎用例的根目录（<tmp>/tree）
bool g_treeBuilt = false;

// 自造一棵小树（不依赖 Python 的 fixtures.py）
void ensureTree() {
    if (g_treeBuilt) return;
    g_tree = P("tree");

    t_write("tree\\note.txt", "TODO at root level\nsecond line\n");
    t_write("tree\\src\\main.py", "#!/usr/bin\nTODO 1\nTODO 2  TODO 3\n\nx\n");
    t_write("tree\\src\\util\\help.py", "def h():\n    # TODO hint\n    return 1\n");
    t_write("tree\\docs\\说明.md", "# 标题\n关键词：需要修复\n需要修复两处，需要修复。\n");
    t_write("tree\\legacy\\old_gbk.txt", toCodePageBytes("旧版文档\n需要修复\n", 54936));
    t_write("tree\\legacy\\u16.txt", bom16Le() + toUtf16LeBytes("UTF16 TODO here\n第二行 TODO 结束\n"));
    t_write("tree\\misc\\empty.txt", "");

    // 二进制：含 NUL 与两个 TODO，且不含换行 → 只有 1 行
    std::string pat = bytesOf({0x7F, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x00, 0x00, 0x04, 0x05,
                               0x00, 0x06, 0x07, 0x00, 0x08});
    std::string blob = "TODO";
    for (int i = 0; i < 10; ++i) blob += pat;
    blob += "TODO";
    for (int i = 0; i < 10; ++i) blob += pat;
    t_write("tree\\misc\\blob.bin", blob);

    // 约 3000 字节、3 个 TODO 分布在 3 行
    std::string big;
    for (int i = 0; i < 75; ++i) {
        char buf[64];
        if (i == 10 || i == 30 || i == 60)
            std::snprintf(buf, sizeof(buf), "filler %03d TODO alpha padded filler %03d", i, i);
        else
            std::snprintf(buf, sizeof(buf), "filler %03d plain alpha padded filler %03d", i, i);
        std::string line(buf);
        while (line.size() < 39) line.push_back('.');
        big += line;
        big.push_back('\n');
    }
    t_write("tree\\misc\\big.txt", big);

    t_write("tree\\node_modules\\skip.py", "# TODO should be ignored\n");
    t_write("tree\\.git\\config", "# TODO should be ignored\n");
    t_write("tree\\deep\\a\\b\\c\\d.txt", "TODO deep\nx\n");
    t_write("tree\\nonl.txt", "TODO no trailing newline");
    t_write("tree\\crlf.txt", "line1 TODO here\r\nline2\r\n");

    g_treeBuilt = true;

    // 自检：文件数与关键体积，避免"用例假绿"
    std::vector<std::string> names;
    std::vector<int64_t> sizes;
    sf::SearchOptions probe;
    probe.root = g_tree;
    probe.query = "x";
    sf::walkFiles(
        g_tree, probe, nullptr,
        [&](const std::string& p, int64_t sz) {
            names.push_back(sf::path::relpath(p, g_tree));
            sizes.push_back(sz);
            return true;
        },
        [](const std::string&, const std::string&) {});
    CHECK_EQ(names.size(), static_cast<size_t>(12));  // 14 个文件剪掉 node_modules 与 .git
    int64_t bigSize = 0, emptySize = -1;
    for (size_t i = 0; i < names.size(); ++i) {
        if (sf::path::basename(names[i]) == "big.txt") bigSize = sizes[i];
        if (sf::path::basename(names[i]) == "empty.txt") emptySize = sizes[i];
    }
    CHECK(bigSize >= 2500 && bigSize <= 3500);
    CHECK_EQ(emptySize, static_cast<int64_t>(0));
}

sf::SearchOptions treeOpts(const std::string& query) {
    sf::SearchOptions o;
    o.root = g_tree;
    o.query = query;
    return o;
}

void runSearch(const sf::SearchOptions& o, std::vector<sf::FileHit>& hits, sf::SearchStats& stats,
               const std::atomic<bool>* cancel = nullptr) {
    sf::SearchEngine eng;
    std::string err;
    if (!sf::SearchEngine::create(o, err, eng))
        throw std::runtime_error("SearchEngine::create 失败: " + err);
    stats = eng.search(
        [&hits](const sf::FileHit& h) { hits.push_back(h); }, nullptr, cancel);
}

std::string relOf(const std::string& p) { return sf::path::relpath(p, g_tree); }

const sf::FileHit* findHit(const std::vector<sf::FileHit>& hits, const std::string& rel) {
    for (size_t i = 0; i < hits.size(); ++i)
        if (relOf(hits[i].path) == rel) return &hits[i];
    return nullptr;
}

std::string hitNames(const std::vector<sf::FileHit>& hits) {
    std::string s;
    for (size_t i = 0; i < hits.size(); ++i) {
        if (i) s += ", ";
        s += relOf(hits[i].path);
    }
    return s;
}

void checkHit(const std::vector<sf::FileHit>& hits, const char* rel, int occ, int ln, int line) {
    const sf::FileHit* h = findHit(hits, rel);
    if (!h) {
        ++g_failed;
        std::string item = g_case + " (line " + std::to_string(line) +
                           "): 结果里没有 " + rel + "；实际=[" + hitNames(hits) + "]";
        g_failedList.push_back(item);
        std::printf("  FAIL %s\n", item.c_str());
        return;
    }
    if (h->occurrences != occ || h->hitLines() != ln) {
        ++g_failed;
        std::string item = g_case + " (line " + std::to_string(line) + "): " + rel + " 期望 (" +
                           std::to_string(occ) + "," + std::to_string(ln) + ") 实际 (" +
                           std::to_string(h->occurrences) + "," + std::to_string(h->hitLines()) + ")";
        g_failedList.push_back(item);
        std::printf("  FAIL %s\n", item.c_str());
        return;
    }
    ++g_passed;
}

void checkAbsent(const std::vector<sf::FileHit>& hits, const char* rel, int line) {
    if (findHit(hits, rel)) {
        ++g_failed;
        std::string item =
            g_case + " (line " + std::to_string(line) + "): " + rel + " 不该出现在结果里";
        g_failedList.push_back(item);
        std::printf("  FAIL %s\n", item.c_str());
        return;
    }
    ++g_passed;
}

#define CHECK_HIT(hits, rel, occ, ln) checkHit((hits), (rel), (occ), (ln), __LINE__)
#define CHECK_ABSENT(hits, rel) checkAbsent((hits), (rel), __LINE__)

// ---- C1 默认选项下的总量与逐文件计数
void c_todo_counts() {
    ensureTree();
    std::vector<sf::FileHit> hits;
    sf::SearchStats st;
    runSearch(treeOpts("TODO"), hits, st);

    CHECK_EQ(st.filesMatched, static_cast<int64_t>(8));
    CHECK_EQ(st.errors.size(), static_cast<size_t>(0));
    CHECK_EQ(st.skipped, static_cast<int64_t>(2));  // empty + binary
    CHECK_EQ(st.filesScanned, static_cast<int64_t>(12));
    CHECK_EQ(st.cancelled, false);
    CHECK_EQ(st.limitReached, false);

    CHECK_HIT(hits, "note.txt", 1, 1);
    CHECK_HIT(hits, "src\\main.py", 3, 2);
    CHECK_HIT(hits, "src\\util\\help.py", 1, 1);
    CHECK_HIT(hits, "legacy\\u16.txt", 2, 2);
    CHECK_HIT(hits, "misc\\big.txt", 3, 3);
    CHECK_HIT(hits, "deep\\a\\b\\c\\d.txt", 1, 1);
    CHECK_HIT(hits, "nonl.txt", 1, 1);
    CHECK_HIT(hits, "crlf.txt", 1, 1);

    // 逐文件表加总 = 总量（自洽校验）
    int sumOcc = 0, sumLines = 0;
    for (size_t i = 0; i < hits.size(); ++i) {
        sumOcc += hits[i].occurrences;
        sumLines += hits[i].hitLines();
    }
    CHECK_EQ(st.occurrences, static_cast<int64_t>(sumOcc));
    CHECK_EQ(st.matchedLines, static_cast<int64_t>(sumLines));
    CHECK_EQ(st.filesMatched, static_cast<int64_t>(hits.size()));
    // 逐文件表算出来是 13 次 / 12 行；任务书写的是 occurrences==12。
    std::printf("     实测 occurrences=%lld matchedLines=%lld（任务书写 occurrences==12）\n",
                static_cast<long long>(st.occurrences), static_cast<long long>(st.matchedLines));
    CHECK_EQ(st.occurrences, static_cast<int64_t>(13));
    CHECK_EQ(st.matchedLines, static_cast<int64_t>(12));
    CHECK_SPEC(st.occurrences == 12, "occurrences==12");

    CHECK_ABSENT(hits, "node_modules\\skip.py");
    CHECK_ABSENT(hits, ".git\\config");
    CHECK_ABSENT(hits, "misc\\blob.bin");
    CHECK_ABSENT(hits, "misc\\empty.txt");
    CHECK_EQ(hits.size(), static_cast<size_t>(8));
}

// ---- C2 编码标签
void c_encoding_labels() {
    ensureTree();
    std::vector<sf::FileHit> hits;
    sf::SearchStats st;
    runSearch(treeOpts("TODO"), hits, st);
    struct { const char* rel; const char* enc; } want[] = {
        {"note.txt", "utf-8"}, {"legacy\\u16.txt", "utf-16-le"},
    };
    for (size_t i = 0; i < sizeof(want) / sizeof(want[0]); ++i) {
        const sf::FileHit* h = findHit(hits, want[i].rel);
        CHECK(h != nullptr);
        if (h) CHECK_STREQ(h->encoding, want[i].enc);
    }

    hits.clear();
    runSearch(treeOpts(CN_XU_YAO_XIU_FU), hits, st);
    const sf::FileHit* md = findHit(hits, "docs\\说明.md");
    CHECK(md != nullptr);
    if (md) CHECK_STREQ(md->encoding, "utf-8");
    const sf::FileHit* gbk = findHit(hits, "legacy\\old_gbk.txt");
    CHECK(gbk != nullptr);
    if (gbk) {
        CHECK_STREQ(gbk->encoding, "gb18030");
        CHECK(!gbk->hits.empty());
        if (!gbk->hits.empty())
            CHECK(gbk->hits[0].excerpt.find(CN_XU_YAO_XIU_FU) != std::string::npos);
    }
}

// ---- C3 中文查询
void c_chinese_query() {
    ensureTree();
    std::vector<sf::FileHit> hits;
    sf::SearchStats st;
    runSearch(treeOpts(CN_XU_YAO_XIU_FU), hits, st);
    CHECK_HIT(hits, "docs\\说明.md", 3, 2);
    // 任务书写 old_gbk.txt (2,2)，但给定的文件内容"旧版文档\n需要修复\n"只有 1 处 1 行。
    std::printf("     实测 old_gbk.txt 命中（任务书期望 (2,2)）\n");
    CHECK_HIT(hits, "legacy\\old_gbk.txt", 1, 1);
    CHECK_SPEC(findHit(hits, "legacy\\old_gbk.txt") &&
                   findHit(hits, "legacy\\old_gbk.txt")->occurrences == 2,
               "old_gbk.txt 需要修复 == (2,2)");
    CHECK_EQ(hits.size(), static_cast<size_t>(2));
    CHECK_EQ(st.occurrences, static_cast<int64_t>(4));
}

// ---- C4 caseSensitive / wholeWord / useRegex 组合
void c_option_combos() {
    ensureTree();
    std::vector<sf::FileHit> hits;
    sf::SearchStats st;

    sf::SearchOptions o = treeOpts("todo");
    o.caseSensitive = true;
    runSearch(o, hits, st);
    CHECK_EQ(hits.size(), static_cast<size_t>(0));  // 这棵树里没有小写 todo

    hits.clear();
    o = treeOpts("todo");  // 忽略大小写：TODO 全部命中
    runSearch(o, hits, st);
    CHECK_EQ(st.occurrences, static_cast<int64_t>(13));
    const sf::FileHit* mh = findHit(hits, "src\\main.py");
    CHECK(mh != nullptr);
    if (mh) {
        CHECK_EQ(mh->occurrences, 3);
        CHECK_EQ(mh->hitLines(), 2);
    }

    hits.clear();
    o = treeOpts("TODO");
    o.wholeWord = true;
    runSearch(o, hits, st);
    CHECK_HIT(hits, "src\\main.py", 3, 2);
    CHECK_HIT(hits, "legacy\\u16.txt", 2, 2);
    CHECK_HIT(hits, "crlf.txt", 1, 1);

    hits.clear();
    o = treeOpts("TODO \\d");
    o.useRegex = true;
    runSearch(o, hits, st);
    CHECK_EQ(hits.size(), static_cast<size_t>(1));
    CHECK_HIT(hits, "src\\main.py", 3, 2);  // "TODO 1" 1 处 + "TODO 2  TODO 3" 2 处，共 2 行

    hits.clear();
    o = treeOpts("需要修复|TODO middle");
    o.useRegex = true;
    o.caseSensitive = true;
    runSearch(o, hits, st);
    CHECK_HIT(hits, "docs\\说明.md", 3, 2);
    CHECK_HIT(hits, "legacy\\old_gbk.txt", 1, 1);
    CHECK_EQ(hits.size(), static_cast<size_t>(2));

    hits.clear();
    o = treeOpts("TODO");
    o.useRegex = true;
    o.wholeWord = true;
    o.caseSensitive = true;
    {
        sf::SearchEngine eng;
        std::string err;
        if (!sf::SearchEngine::create(o, err, eng)) {
            FAIL("引擎拒绝 正则+全词：\"" + err +
                 "\"（根因同 B.whole_word_trio：sf_regex.cpp:1409 全词包装缺感叹号）");
        } else {
            sf::SearchStats st2 = eng.search(
                [&hits](const sf::FileHit& h) { hits.push_back(h); }, nullptr, nullptr);
            CHECK_EQ(st2.occurrences, static_cast<int64_t>(13));
            CHECK_HIT(hits, "src\\main.py", 3, 2);
        }
    }

    // 行号 / span / excerpt
    hits.clear();
    o = treeOpts("TODO");
    runSearch(o, hits, st);
    mh = findHit(hits, "src\\main.py");
    CHECK(mh != nullptr);
    if (mh) {
        CHECK_EQ(mh->hits.size(), static_cast<size_t>(2));
        if (mh->hits.size() == 2) {
            CHECK_EQ(mh->hits[0].lineNo, 2);
            CHECK_EQ(mh->hits[0].count, 1);
            CHECK_EQ(mh->hits[1].lineNo, 3);
            CHECK_EQ(mh->hits[1].count, 2);
            CHECK_EQ(mh->hits[1].spans.size(), static_cast<size_t>(2));
            if (mh->hits[1].spans.size() == 2) {
                CHECK_EQ(mh->hits[1].spans[0].first, 0);
                CHECK_EQ(mh->hits[1].spans[0].second, 4);
                CHECK_EQ(mh->hits[1].spans[1].first, 8);
                CHECK_EQ(mh->hits[1].spans[1].second, 12);
            }
            CHECK_STREQ(mh->hits[0].excerpt, "TODO 1");
        }
    }
    const sf::FileHit* crlf = findHit(hits, "crlf.txt");
    CHECK(crlf != nullptr);
    if (crlf && !crlf->hits.empty()) CHECK_EQ(crlf->hits[0].lineNo, 1);
    const sf::FileHit* nonl = findHit(hits, "nonl.txt");
    CHECK(nonl != nullptr);
    if (nonl && !nonl->hits.empty()) CHECK_EQ(nonl->hits[0].lineNo, 1);
}

// ---- C5 include / exclude globs
void c_globs() {
    ensureTree();
    std::vector<sf::FileHit> hits;
    sf::SearchStats st;

    sf::SearchOptions o = treeOpts("TODO");
    o.includeGlobs = {"*.py"};
    runSearch(o, hits, st);
    std::set<std::string> got;
    for (size_t i = 0; i < hits.size(); ++i) got.insert(relOf(hits[i].path));
    std::set<std::string> want;
    want.insert("src\\main.py");
    want.insert("src\\util\\help.py");
    CHECK_STREQ(setJoin(got), setJoin(want));

    hits.clear();
    o = treeOpts("TODO");
    o.excludeGlobs = {"*.py", "*.md"};
    runSearch(o, hits, st);
    CHECK_ABSENT(hits, "src\\main.py");
    CHECK_ABSENT(hits, "src\\util\\help.py");
    CHECK_ABSENT(hits, "docs\\说明.md");
    CHECK_HIT(hits, "note.txt", 1, 1);
}

// ---- C6 recursive / excludeDirs
void c_recursion_and_exclude_dirs() {
    ensureTree();
    std::vector<sf::FileHit> hits;
    sf::SearchStats st;

    sf::SearchOptions o = treeOpts("TODO");
    o.recursive = false;
    runSearch(o, hits, st);
    std::set<std::string> got;
    for (size_t i = 0; i < hits.size(); ++i) got.insert(relOf(hits[i].path));
    std::set<std::string> want;
    want.insert("note.txt");
    want.insert("nonl.txt");
    want.insert("crlf.txt");
    CHECK_STREQ(setJoin(got), setJoin(want));

    hits.clear();
    o = treeOpts("TODO");
    o.excludeDirs = {"legacy"};
    runSearch(o, hits, st);
    CHECK_ABSENT(hits, "legacy\\u16.txt");
    CHECK_HIT(hits, "note.txt", 1, 1);
    CHECK_HIT(hits, "src\\main.py", 3, 2);

    hits.clear();
    o = treeOpts("TODO");
    o.excludeDirs = {"legacy", "misc", "deep", "docs", "node_modules", ".git"};
    runSearch(o, hits, st);
    got.clear();
    for (size_t i = 0; i < hits.size(); ++i) got.insert(relOf(hits[i].path));
    want.clear();
    want.insert("src\\main.py");
    want.insert("src\\util\\help.py");
    want.insert("note.txt");
    want.insert("nonl.txt");
    want.insert("crlf.txt");
    CHECK_STREQ(setJoin(got), setJoin(want));
    CHECK_EQ(st.skipped, static_cast<int64_t>(0));  // empty/blob 都在被排除的 misc 里
}

// ---- C7 体积上限与 skipBinary
void c_size_and_binary() {
    ensureTree();
    std::vector<sf::FileHit> hits;
    sf::SearchStats st;

    sf::SearchOptions o = treeOpts("TODO");
    o.maxFileMb = 0.001;  // int(0.001*1024*1024) = 1048 字节
    runSearch(o, hits, st);
    CHECK_ABSENT(hits, "misc\\big.txt");
    CHECK(st.skipped >= 1);

    hits.clear();
    o = treeOpts("TODO");
    o.skipBinary = false;
    runSearch(o, hits, st);
    CHECK_HIT(hits, "misc\\blob.bin", 2, 1);
    CHECK_HIT(hits, "misc\\big.txt", 3, 3);

    hits.clear();
    runSearch(treeOpts("TODO"), hits, st);
    CHECK_ABSENT(hits, "misc\\blob.bin");
}

// ---- C8 maxFiles 上限
void c_max_files() {
    ensureTree();
    std::vector<sf::FileHit> hits;
    sf::SearchStats st;
    sf::SearchOptions o = treeOpts("TODO");
    o.maxFiles = 2;
    runSearch(o, hits, st);
    CHECK_EQ(st.limitReached, true);
    CHECK(hits.size() <= 2);
    CHECK(st.filesMatched <= 2);
}

// ---- C9 取消
void c_cancel() {
    std::string dir = P("cancel");
    t_mkdir(dir);
    for (int i = 0; i < 600; ++i) {
        std::string body;
        for (int k = 0; k < 20; ++k) body += std::string(200, 'x') + " TODO\n";
        t_write("cancel\\f" + std::to_string(i) + ".txt", body);
    }
    std::atomic<bool> cancel(true);  // 预先置位
    sf::SearchOptions o;
    o.root = dir;
    o.query = "TODO";
    std::vector<sf::FileHit> hits;
    sf::SearchStats st;
    runSearch(o, hits, st, &cancel);
    CHECK_EQ(st.cancelled, true);
    CHECK(st.filesScanned < 600);
    sf::removeTree(dir);
    CHECK(sf::pathExists(dir) == false);
}

// ---- C10 onProgress 快照独立性
void c_progress_snapshot() {
    ensureTree();
    sf::SearchEngine eng;
    std::string err;
    CHECK(sf::SearchEngine::create(treeOpts("TODO"), err, eng));
    std::vector<sf::SearchStats> seen;
    sf::SearchStats st = eng.search(
        nullptr, [&seen](const sf::SearchStats& s) { seen.push_back(s); }, nullptr, 0.0);
    CHECK(!seen.empty());
    if (!seen.empty()) {
        CHECK_EQ(seen.back().occurrences, st.occurrences);
        sf::SearchStats copy = seen.back();
        copy.filesScanned = -12345;  // 改快照不能污染真实统计
        CHECK(st.filesScanned != -12345);
        CHECK_EQ(seen.back().filesScanned, st.filesScanned);
    }
    CHECK_EQ(st.filesMatched, static_cast<int64_t>(8));
}

// ---- C11 create 的错误信息
void c_create_errors() {
    sf::SearchEngine eng;
    std::string err;

    sf::SearchOptions o = treeOpts("TODO(");
    o.useRegex = true;
    CHECK_EQ(sf::SearchEngine::create(o, err, eng), false);
    CHECK(sf::startsWith(err, "正则表达式错误："));
    CHECK(err.size() > std::string("正则表达式错误：").size());

    err.clear();
    o = treeOpts("");
    CHECK_EQ(sf::SearchEngine::create(o, err, eng), false);
    CHECK_STREQ(err, "请输入要搜索的内容");

    err.clear();
    o = treeOpts("[a-");
    o.useRegex = true;
    CHECK_EQ(sf::SearchEngine::create(o, err, eng), false);
    CHECK(sf::startsWith(err, "正则表达式错误："));
}

// ---- C12 walkFiles 直连：空文件与超大文件照样产出
void c_walkfiles_direct() {
    ensureTree();
    std::map<std::string, int64_t> sizes;
    std::string errDir;
    sf::SearchOptions o = treeOpts("TODO");
    sf::walkFiles(
        g_tree, o, nullptr,
        [&](const std::string& p, int64_t sz) {
            sizes[sf::path::relpath(p, g_tree)] = sz;
            return true;
        },
        [&](const std::string&, const std::string& msg) { errDir += msg; });
    CHECK_EQ(errDir.size(), static_cast<size_t>(0));
    CHECK(sizes.count("misc\\empty.txt") != 0);
    CHECK(sizes.count("misc\\big.txt") != 0);
    CHECK_EQ(sizes["misc\\empty.txt"], static_cast<int64_t>(0));
    CHECK(sizes["misc\\big.txt"] > 1048);
    int64_t noteSize = sf::fileSize(P("tree\\note.txt"));
    CHECK_EQ(sizes["note.txt"], noteSize);
    CHECK(sizes.count("node_modules\\skip.py") == 0);
    CHECK(sizes.count(".git\\config") == 0);

    // sink 返回 false 应提前结束遍历
    int n = 0;
    sf::walkFiles(
        g_tree, o, nullptr,
        [&](const std::string&, int64_t) {
            ++n;
            return false;
        },
        [&](const std::string&, const std::string&) {});
    CHECK_EQ(n, 1);
}

// ---- C13 目录不存在不崩
void c_missing_root() {
    ensureTree();
    sf::SearchOptions o = treeOpts("TODO");
    o.root = t_join(g_tree, "nope");
    std::vector<sf::FileHit> hits;
    sf::SearchStats st;
    runSearch(o, hits, st);
    CHECK_EQ(st.filesScanned, static_cast<int64_t>(0));
    CHECK_EQ(hits.size(), static_cast<size_t>(0));

    // 直接调 walkFiles：不存在的 root 走 onError，不能抛异常
    bool sawError = false;
    sf::walkFiles(
        t_join(g_tree, "nope"), o, nullptr,
        [](const std::string&, int64_t) { return true; },
        [&](const std::string&, const std::string&) { sawError = true; });
    CHECK_EQ(sawError, true);
}

// ---- C14 连跑 20 次结果稳定（并发无竞态）
void c_repeat_stability() {
    ensureTree();
    long long firstOcc = -1, firstScanned = -1;
    for (int run = 0; run < 20; ++run) {
        std::vector<sf::FileHit> hits;
        sf::SearchStats st;
        runSearch(treeOpts("TODO"), hits, st);
        if (run == 0) {
            firstOcc = static_cast<long long>(st.occurrences);
            firstScanned = static_cast<long long>(st.filesScanned);
        }
        CHECK_EQ(static_cast<long long>(st.occurrences), firstOcc);
        CHECK_EQ(static_cast<long long>(st.filesScanned), firstScanned);
        CHECK_EQ(static_cast<long long>(st.filesMatched), static_cast<int64_t>(8));
        CHECK_EQ(static_cast<long long>(st.matchedLines), static_cast<int64_t>(12));
    }
}

}  // namespace

// ==================================================================== D. fnmatch / models
namespace {

void d_fnmatch() {
    CHECK_EQ(sf::fnmatch("a.py", "*.py"), true);
    CHECK_EQ(sf::fnmatch("a.PY", "*.py"), true);   // Windows 下大小写不敏感
    CHECK_EQ(sf::fnmatch("a.md", "*.py"), false);
    CHECK_EQ(sf::fnmatch("main.py", "main?py"), true);
    // Python 的 fnmatch 不做花括号展开，所以这条必须是 false
    CHECK_EQ(sf::fnmatch("x.txt", "*.{py,txt}"), false);
    CHECK_EQ(sf::fnmatch("[a].py", "*[a]*"), true);
    CHECK_EQ(sf::fnmatch("a.py", "py"), false);
    CHECK_EQ(sf::matchGlobs("x.md", std::vector<std::string>{"*.py", "*.md"}), true);
    CHECK_EQ(sf::matchGlobs("x.c", std::vector<std::string>{"*.py", "*.md"}), false);
}

void d_parse_glob_list() {
    std::vector<std::string> v = sf::parseGlobList("py, md;txt");
    CHECK_EQ(v.size(), static_cast<size_t>(3));
    if (v.size() == 3) {
        CHECK_STREQ(v[0], "*.py");
        CHECK_STREQ(v[1], "*.md");
        CHECK_STREQ(v[2], "*.txt");
    }
    v = sf::parseGlobList("*.py,*.py");
    CHECK_EQ(v.size(), static_cast<size_t>(1));
    v = sf::parseGlobList("");
    CHECK_EQ(v.size(), static_cast<size_t>(0));
    v = sf::parseGlobList("a.b");  // 含点不补 "*."
    CHECK_EQ(v.size(), static_cast<size_t>(1));
    if (!v.empty()) CHECK_STREQ(v[0], "a.b");
}

void d_make_excerpt() {
    std::u32string shortLine = sf::utf8ToU32("  hello TODO world  ");
    CHECK_STREQ(sf::makeExcerpt(shortLine, std::vector<std::pair<int, int> >()),
                "hello TODO world");

    std::u32string longLine(300, U'x');
    std::vector<std::pair<int, int> > spans;
    spans.push_back(std::make_pair(200, 204));
    std::string exc = sf::makeExcerpt(longLine, spans);
    std::u32string excU = sf::utf8ToU32(exc);
    CHECK(exc.find("…") != std::string::npos);  // 含省略号
    CHECK(excU.size() <= 241);
    CHECK(excU.size() >= 200);

    // 中文长行必须按码点切，不能切出半个字
    std::u32string cn(300, static_cast<char32_t>(0x4E2D));  // 中
    exc = sf::makeExcerpt(cn, spans);
    std::u32string back = sf::utf8ToU32(exc);
    CHECK_EQ(back.size(), static_cast<size_t>(241));
    bool allZh = back.size() > 2;
    for (size_t i = 1; allZh && i + 1 < back.size(); ++i)
        if (back[i] != static_cast<char32_t>(0x4E2D)) allZh = false;
    CHECK(allZh);
}

void d_default_exclude_dirs() {
    std::vector<std::string> v = sf::defaultExcludeDirs();
    CHECK_EQ(v.size(), static_cast<size_t>(26));
    std::set<std::string> s(v.begin(), v.end());
    CHECK(s.count(".git") == 1);
    CHECK(s.count("node_modules") == 1);
    CHECK(s.count("appdata") == 1);
    sf::SearchOptions o;
    CHECK_EQ(o.excludeDirsOrDefault().size(), static_cast<size_t>(26));
    o.excludeDirs = {"only"};
    CHECK_EQ(o.excludeDirsOrDefault().size(), static_cast<size_t>(1));
    CHECK_EQ(o.maxBytes(), static_cast<int64_t>(10 * 1024 * 1024));
    sf::SearchOptions tiny;
    tiny.maxFileMb = 0.001;
    CHECK_EQ(tiny.maxBytes(), static_cast<int64_t>(1048));
    CHECK_STREQ(o.describe(), "字面量 / 忽略大小写");
    sf::SearchOptions r;
    r.useRegex = true;
    r.caseSensitive = true;
    r.wholeWord = true;
    CHECK_STREQ(r.describe(), "正则 / 区分大小写 / 全词");
}

}  // namespace

// ==================================================================== E. config / opener
namespace {

std::vector<std::pair<std::string, sf::json::Ptr> > kvOf() {
    std::vector<std::pair<std::string, sf::json::Ptr> > kv;
    return kv;
}

// ---- E1 往返
void e_config_roundtrip() {
    std::string path = P("cfg\\a\\config.json");
    if (sf::pathExists(path)) sf::removeFile(path);
    {
        sf::Config cfg(path);
        cfg.load();
        CHECK_EQ(cfg.loadError().size(), static_cast<size_t>(0));
        CHECK_EQ(cfg.recent("recent_dirs").size(), static_cast<size_t>(0));
        CHECK_EQ(cfg.options()->get("context_before")->i, static_cast<int64_t>(10));
        // 文件不存在时绝不创建
        CHECK_EQ(sf::pathExists(path), false);

        cfg.addRecent("recent_dirs", "D:\\proj");
        cfg.addRecent("recent_queries", "TODO");
        std::vector<std::pair<std::string, sf::json::Ptr> > opt = kvOf();
        opt.push_back(std::make_pair("context_before", sf::json::Value::makeInt(25)));
        opt.push_back(std::make_pair("include", sf::json::Value::makeString("*.py")));
        opt.push_back(std::make_pair("case_sensitive", sf::json::Value::makeBool(true)));
        cfg.updateOptions(opt);
        std::vector<std::pair<std::string, sf::json::Ptr> > win;
        win.push_back(std::make_pair("width", sf::json::Value::makeInt(999)));
        win.push_back(std::make_pair("maximized", sf::json::Value::makeBool(true)));
        cfg.setWindow(win);

        sf::AppSpec mine;
        mine.name = "我的编辑器";
        mine.path = "C:\\e\\ed.exe";
        mine.group = "user";
        CHECK_EQ(cfg.addUserApp(mine), true);
        cfg.setLastApp("Code");
        cfg.data()->set("bogus_key", sf::json::Value::makeInt(1));  // 未知键，重载后应消失
        CHECK_EQ(cfg.save(), true);
        CHECK_EQ(sf::pathExists(path), true);
    }
    sf::Config again(path);
    again.load();
    CHECK_EQ(again.loadError().size(), static_cast<size_t>(0));
    std::vector<std::string> dirs = again.recent("recent_dirs");
    CHECK_EQ(dirs.size(), static_cast<size_t>(1));
    if (!dirs.empty()) CHECK_STREQ(dirs[0], "D:\\proj");
    std::vector<std::string> qs = again.recent("recent_queries");
    CHECK_EQ(qs.size(), static_cast<size_t>(1));
    if (!qs.empty()) CHECK_STREQ(qs[0], "TODO");
    CHECK_EQ(again.options()->get("context_before")->i, static_cast<int64_t>(25));
    CHECK_EQ(again.options()->get("case_sensitive")->boolean, true);
    CHECK_STREQ(again.options()->get("include")->s, "*.py");
    CHECK_EQ(again.options()->get("max_file_mb")->isDouble(), true);
    CHECK_EQ(again.window()->get("width")->i, static_cast<int64_t>(999));
    CHECK_EQ(again.window()->get("maximized")->boolean, true);
    std::vector<sf::AppSpec> apps = again.userApps();
    CHECK_EQ(apps.size(), static_cast<size_t>(1));
    if (!apps.empty()) {
        CHECK_STREQ(apps[0].name, "我的编辑器");
        CHECK_STREQ(apps[0].path, "C:\\e\\ed.exe");
    }
    CHECK_STREQ(again.lastApp(), "Code");
    CHECK_EQ(again.data()->has("bogus_key"), false);
}

// ---- E2 损坏 JSON → 备份 + 默认值
void e_config_corrupt() {
    std::string path = P("cfg\\b\\config.json");
    t_write("cfg\\b\\config.json", "{ this is not json");
    sf::Config cfg(path);
    cfg.load();
    CHECK(!cfg.loadError().empty());
    CHECK_EQ(cfg.options()->get("context_before")->i, static_cast<int64_t>(10));
    CHECK(!cfg.brokenBackup().empty());
    CHECK_EQ(sf::isRegularFile(cfg.brokenBackup()), true);
    CHECK(sf::startsWith(sf::path::basename(cfg.brokenBackup()), "config.broken."));
    CHECK(sf::endsWith(cfg.brokenBackup(), ".json"));
    CHECK_EQ(sf::pathExists(path), false);  // 原文件已被改名让位
}

// ---- E3 顶层是数组：默认值、不备份、无 loadError
void e_config_non_dict() {
    std::string path = P("cfg\\c\\config.json");
    t_write("cfg\\c\\config.json", "[1,2,3]");
    sf::Config cfg(path);
    cfg.load();
    CHECK_EQ(cfg.loadError().size(), static_cast<size_t>(0));
    CHECK_EQ(cfg.brokenBackup().size(), static_cast<size_t>(0));
    CHECK_EQ(cfg.options()->get("context_before")->i, static_cast<int64_t>(10));
    CHECK_EQ(sf::pathExists(path), true);  // 没被当成损坏，原文件还在
}

// ---- E4 类型错乱混合体
void e_config_wrong_types() {
    std::string path = P("cfg\\d\\config.json");
    t_write("cfg\\d\\config.json",
            "{\"options\": {\"context_before\": \"not-a-number\", \"use_regex\": true, "
            "\"bogus\": 1}, \"recent_dirs\": [\"ok\", 42], \"window\": {\"width\": \"wide\"}, "
            "\"unrelated\": {\"a\": 1}}");
    sf::Config cfg(path);
    cfg.load();
    CHECK_EQ(cfg.options()->get("context_before")->i, static_cast<int64_t>(10));
    CHECK_EQ(cfg.options()->get("use_regex")->boolean, true);
    CHECK_EQ(cfg.options()->has("bogus"), false);
    std::vector<std::string> dirs = cfg.recent("recent_dirs");
    CHECK_EQ(dirs.size(), static_cast<size_t>(1));
    if (!dirs.empty()) CHECK_STREQ(dirs[0], "ok");
    CHECK_EQ(cfg.window()->get("width")->i, static_cast<int64_t>(1280));
    CHECK_EQ(cfg.data()->has("unrelated"), false);
}

// ---- E5 addRecent 去重与限长
void e_config_add_recent() {
    sf::Config cfg(P("cfg\\e\\config.json"));
    cfg.load();
    for (int i = 0; i < 15; ++i) cfg.addRecent("recent_dirs", "dir" + std::to_string(i), 10);
    std::vector<std::string> v = cfg.recent("recent_dirs");
    CHECK_EQ(v.size(), static_cast<size_t>(10));
    if (!v.empty()) CHECK_STREQ(v[0], "dir14");
    cfg.addRecent("recent_dirs", "dir5", 10);
    v = cfg.recent("recent_dirs");
    CHECK_EQ(v.size(), static_cast<size_t>(10));
    if (!v.empty()) CHECK_STREQ(v[0], "dir5");
    int n = 0;
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i] == "dir5") ++n;
    CHECK_EQ(n, 1);
    cfg.addRecent("recent_dirs", "   ", 10);
    CHECK_EQ(cfg.recent("recent_dirs").size(), static_cast<size_t>(10));
}

// ---- E6 user_apps
void e_config_user_apps() {
    std::string path = P("cfg\\f\\config.json");
    sf::Config cfg(path);
    cfg.load();
    sf::AppSpec a;
    a.name = "我的编辑器";
    a.path = "C:\\e\\ed.exe";
    a.group = "user";
    CHECK_EQ(cfg.addUserApp(a), true);
    CHECK_EQ(cfg.addUserApp(a), false);  // 重复添加被拒
    sf::AppSpec b;
    b.name = "Another";
    b.path = "C:\\f\\f.exe";
    b.group = "user";
    CHECK_EQ(cfg.addUserApp(b), true);
    CHECK_EQ(cfg.userApps().size(), static_cast<size_t>(2));
    CHECK_EQ(cfg.removeUserApp("ANOTHER"), true);  // 大小写不敏感
    CHECK_EQ(cfg.removeUserApp("不存在"), false);
    CHECK_EQ(cfg.userApps().size(), static_cast<size_t>(1));
    if (!cfg.userApps().empty()) CHECK_STREQ(cfg.userApps()[0].name, "我的编辑器");
    CHECK_EQ(cfg.save(), true);
    sf::Config again(path);
    again.load();
    CHECK_EQ(again.userApps().size(), static_cast<size_t>(1));
    if (!again.userApps().empty()) CHECK_STREQ(again.userApps()[0].name, "我的编辑器");
}

// ---- E7 写不进配置位置
void e_config_save_failure() {
    sf::Config cfg("Z:\\nope\\cfg.json");
    cfg.load();
    cfg.setLastApp("Code");
    CHECK_EQ(cfg.save(), false);
    CHECK(sf::startsWith(cfg.saveError(), "配置无法保存"));
    CHECK_EQ(cfg.fallbackNote().size(), static_cast<size_t>(0));
}

// ---- E8 buildCommand 的模板切词
sf::AppSpec specOf(const std::string& name, const std::string& exe, const std::string& path,
                   const std::string& args, const std::string& lineArgs) {
    sf::AppSpec s;
    s.name = name;
    s.exe = exe;
    s.path = path;
    if (!args.empty()) s.args = args;
    s.lineArgs = lineArgs;
    return s;
}

void e_build_command() {
    std::string err;

    // 1) 默认模板：绝对路径、不带引号，整条命令只有 exe + file
    sf::AppSpec s1 = specOf("Fake", "fake.exe", "C:\\tools\\fake.exe", "", "");
    std::vector<std::string> cmd = sf::buildCommand(s1, "C:\\work\\my file.txt", 0, err);
    CHECK_EQ(err.size(), static_cast<size_t>(0));
    CHECK_EQ(cmd.size(), static_cast<size_t>(2));
    if (cmd.size() == 2) {
        CHECK_STREQ(cmd[0], "C:\\tools\\fake.exe");
        CHECK_STREQ(cmd[1], "C:\\work\\my file.txt");
    }

    // 2) -n{line} -a {file}
    sf::AppSpec s2 = specOf("Npp", "notepad++.exe", "C:\\Program Files\\Notepad++\\notepad++.exe",
                            "", "-n{line} -a {file}");
    cmd = sf::buildCommand(s2, "C:\\proj\\a.py", 42, err);
    CHECK_EQ(cmd.size(), static_cast<size_t>(4));
    if (cmd.size() == 4) {
        CHECK_STREQ(cmd[0], "C:\\Program Files\\Notepad++\\notepad++.exe");
        CHECK_STREQ(cmd[1], "-n42");
        CHECK_STREQ(cmd[2], "-a");
        CHECK(sf::endsWith(cmd[3], "a.py"));
    }

    // 3) -g "{file}:{line}"：路径与行号必须在同一个参数里
    sf::AppSpec s3 = specOf("Code", "Code.exe", "C:\\VsCode\\Code.exe", "",
                            "-g \"{file}:{line}\"");
    cmd = sf::buildCommand(s3, "C:\\proj\\a.py", 7, err);
    CHECK_EQ(cmd.size(), static_cast<size_t>(3));
    if (cmd.size() == 3) {
        CHECK_STREQ(cmd[1], "-g");
        CHECK_STREQ(cmd[2], "C:\\proj\\a.py:7");
    }

    // 4) line<=0 回退到 args 模板
    cmd = sf::buildCommand(s3, "C:\\proj\\a.py", 0, err);
    CHECK_EQ(cmd.size(), static_cast<size_t>(2));
    if (cmd.size() == 2) CHECK_STREQ(cmd[1], "C:\\proj\\a.py");

    // 5) 不支持定位行的应用：带 line 也只产出 2 段
    sf::AppSpec s5 = specOf("Notepad", "notepad.exe", "C:\\Windows\\notepad.exe", "", "");
    CHECK_EQ(s5.supportsLine(), false);
    cmd = sf::buildCommand(s5, "C:\\proj\\a.py", 99, err);
    CHECK_EQ(cmd.size(), static_cast<size_t>(2));

    // 6) .cmd 自动加 cmd.exe /d /c 包装
    sf::AppSpec s6 = specOf("Code", "code", "C:\\VsCode\\bin\\code.cmd", "", "");
    cmd = sf::buildCommand(s6, "C:\\a.py", 3, err);
    CHECK(cmd.size() >= 4);
    if (cmd.size() >= 4) {
        CHECK_STREQ(cmd[0], "cmd.exe");
        CHECK_STREQ(cmd[1], "/d");
        CHECK_STREQ(cmd[2], "/c");
        CHECK_STREQ(cmd[3], "C:\\VsCode\\bin\\code.cmd");
    }

    // 7) shell 元字符必须留在同一个参数里
    std::string tricky = "C:\\tmp\\weird & \"quote\" $name.txt";
    sf::AppSpec s7 = specOf("Fake", "fake.exe", "C:\\t\\fake.exe", "", "");
    cmd = sf::buildCommand(s7, tricky, 0, err);
    CHECK_EQ(cmd.size(), static_cast<size_t>(2));
    if (cmd.size() == 2) CHECK_STREQ(cmd[1], tricky);

    // 8) {dir} 占位符
    sf::AppSpec s8 = specOf("Fake", "fake.exe", "C:\\t\\fake.exe", "\"{dir}\" \"{file}\"", "");
    cmd = sf::buildCommand(s8, "C:\\proj\\a.py", 0, err);
    CHECK_EQ(cmd.size(), static_cast<size_t>(3));
    if (cmd.size() == 3) CHECK_STREQ(cmd[1], "C:\\proj");

    // 9) 引号不配对的坏模板：不崩，仍能产出 exe + 至少一个参数
    sf::AppSpec s9 = specOf("Fake", "fake.exe", "C:\\t\\fake.exe", "\"{file}", "");
    cmd = sf::buildCommand(s9, "C:\\a.py", 0, err);
    CHECK(cmd.size() >= 2);
    if (!cmd.empty()) CHECK_STREQ(cmd[0], "C:\\t\\fake.exe");

    // 10) exe 与 path 都为空：记 error 并返回空列表（不抛异常）
    sf::AppSpec s10 = specOf("Ghost", "", "", "", "");
    cmd = sf::buildCommand(s10, "C:\\a.py", 0, err);
    CHECK_EQ(cmd.size(), static_cast<size_t>(0));
    CHECK(!err.empty());

    // 含空格的中文路径也不能被拆开
    sf::AppSpec s11 = specOf("Fake", "fake.exe", "C:\\t\\fake.exe", "", "-n{line} {file}");
    cmd = sf::buildCommand(s11, "C:\\项目 目录\\文件 名.py", 5, err);
    CHECK_EQ(cmd.size(), static_cast<size_t>(3));
    if (cmd.size() == 3) {
        CHECK_STREQ(cmd[1], "-n5");
        CHECK_STREQ(cmd[2], "C:\\项目 目录\\文件 名.py");
    }
}

// ---- E9 固定系统命令
void e_system_commands() {
    std::vector<std::string> cmd = sf::openAsCommand("C:\\a\\b.txt");
    CHECK_EQ(cmd.size(), static_cast<size_t>(3));
    if (cmd.size() == 3) {
        CHECK_STREQ(cmd[0], "rundll32.exe");
        CHECK_STREQ(cmd[1], "shell32.dll,OpenAs_RunDLL");
        CHECK(sf::endsWith(cmd[2], "b.txt"));
    }
    cmd = sf::revealCommand("C:\\a\\b.txt");
    CHECK_EQ(cmd.size(), static_cast<size_t>(2));
    if (cmd.size() == 2) {
        CHECK_STREQ(cmd[0], "explorer.exe");
        CHECK(sf::startsWith(cmd[1], "/select,"));
    }
    cmd = sf::terminalCommand("C:\\a");
    CHECK(cmd.size() >= 2);
    if (cmd.size() >= 2) {
        CHECK_STREQ(cmd[0], "cmd.exe");
        CHECK_STREQ(cmd[1], "/K");
    }
}

// ---- E10 baseAppName / specFromDict / knownApps
void e_spec_and_names() {
    CHECK_STREQ(sf::baseAppName("C:\\tools\\myeditor.exe"), "myeditor");
    CHECK_STREQ(sf::baseAppName("C:\\tools\\run.cmd"), "run");
    CHECK_STREQ(sf::baseAppName(""), "自定义应用");

    sf::json::Ptr o = sf::json::Value::makeObject();
    o->set("path", sf::json::Value::makeString("C:\\tools\\myeditor.exe"));
    o->set("group", sf::json::Value::makeString("user"));
    o->set("evil", sf::json::Value::makeInt(1));  // 未知键必须被丢掉
    sf::AppSpec spec = sf::specFromDict(o);
    CHECK_STREQ(spec.name, "myeditor");
    CHECK_STREQ(spec.group, "user");
    CHECK_EQ(spec.args, std::string("\"{file}\""));  // dataclass 默认值保留
    CHECK_EQ(spec.lineArgs.size(), static_cast<size_t>(0));

    // 往返
    sf::AppSpec mine;
    mine.name = "我的编辑器";
    mine.exe = "ed.exe";
    mine.path = "C:\\e\\ed.exe";
    mine.lineArgs = "-l{line} {file}";
    mine.group = "user";
    sf::AppSpec back = sf::specFromDict(sf::specToDict(mine));
    CHECK_STREQ(back.name, mine.name);
    CHECK_STREQ(back.exe, mine.exe);
    CHECK_STREQ(back.path, mine.path);
    CHECK_STREQ(back.args, mine.args);
    CHECK_STREQ(back.lineArgs, mine.lineArgs);
    CHECK_STREQ(back.group, mine.group);

    CHECK_EQ(sf::knownApps().size(), static_cast<size_t>(24));
    for (size_t i = 0; i < sf::knownApps().size(); ++i) {
        const sf::AppSpec& k = sf::knownApps()[i];
        CHECK(!k.name.empty());
        CHECK(!k.exe.empty());
        std::string e2;
        std::vector<std::string> c2 =
            sf::buildCommand(specOf(k.name, k.exe, "C:\\bin\\" + k.exe, "", ""),
                             "C:\\tmp\\文件 名.py", 0, e2);
        CHECK(c2.size() >= 2);
        bool hasName = false;
        for (size_t j = 0; j < c2.size(); ++j)
            if (c2[j].find("文件 名.py") != std::string::npos) hasName = true;
        CHECK(hasName);
        // 带行号时同样必须把文件名完整传进去
        c2 = sf::buildCommand(specOf(k.name, k.exe, "C:\\bin\\" + k.exe, "", k.lineArgs),
                              "C:\\tmp\\文件 名.py", 5, e2);
        hasName = false;
        for (size_t j = 0; j < c2.size(); ++j)
            if (c2[j].find("文件 名.py") != std::string::npos) hasName = true;
        CHECK(hasName);
    }
    // 注册表值清洗
    CHECK_STREQ(sf::cleanExeValue("\"C:\\a\\b.exe\" \"%1\" %*"), "C:\\a\\b.exe");
    CHECK_STREQ(sf::cleanExeValue("C:\\a\\b.exe"), "C:\\a\\b.exe");
    CHECK_EQ(sf::cleanExeValue("").size(), static_cast<size_t>(0));
}

// ---- E11 detectApps 只列本机真装了的应用
void e_detect_apps() {
    std::string self = sf::path::executablePath();
    CHECK(!self.empty());
    sf::AppSpec mine;
    mine.name = "本测试程序";
    mine.exe = sf::path::basename(self);
    mine.path = self;
    mine.group = "user";
    std::vector<sf::AppSpec> users;
    users.push_back(mine);
    std::vector<sf::AppSpec> got = sf::detectApps(users, false);
    bool hasMine = false;
    for (size_t i = 0; i < got.size(); ++i) {
        CHECK(!got[i].path.empty());
        CHECK_EQ(sf::isRegularFile(got[i].path), true);
        if (got[i].name == "本测试程序") hasMine = true;
    }
    CHECK_EQ(hasMine, true);

    sf::AppSpec ghost;
    ghost.name = "Ghost编辑器";
    ghost.exe = "zz_definitely_not_installed_xyz_9k21.exe";
    ghost.group = "user";
    std::vector<sf::AppSpec> users2;
    users2.push_back(ghost);
    got = sf::detectApps(users2, false);
    for (size_t i = 0; i < got.size(); ++i)
        CHECK(got[i].name != "Ghost编辑器");
}

}  // namespace

// ==================================================================== F. 资源与稳定性
namespace {

std::string workingSetMB() {
    // K32GetProcessMemoryInfo 由 kernel32 导出（Vista+），无需额外链接 psapi.lib
    PROCESS_MEMORY_COUNTERS_EX pmc;
    pmc.cb = sizeof(pmc);
    if (!::K32GetProcessMemoryInfo(::GetCurrentProcess(),
                                   reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc)))
        return std::string("?") + std::to_string(static_cast<long long>(::GetLastError()));
    SIZE_T ws = pmc.WorkingSetSize;
    SIZE_T pf = pmc.PagefileUsage;
    return std::to_string(static_cast<long long>(ws / (1024 * 1024))) + " MB(工作集)/" +
           std::to_string(static_cast<long long>(pf / (1024 * 1024))) + " MB(提交)";
}

// ---- F1 反复 build + finditer 十万次
void f_matcher_stress() {
    std::vector<std::u32string> docs;
    docs.push_back(sf::utf8ToU32("# TODO 12 filler filler filler"));
    docs.push_back(sf::utf8ToU32("no match here at all"));
    docs.push_back(sf::utf8ToU32(std::string(CN_ZHONGWEN) + " TODO 9 " + CN_ZHONGWEN));

    long long hits = 0;
    int buildFail = 0;
    const int kIters = 100000;
    std::string memBefore = workingSetMB();
    DWORD t0 = ::GetTickCount();
    for (int i = 0; i < kIters; ++i) {
        bool useRegex = (i % 2) == 0;
        // 全词只在字面量分支上压：正则+全词目前是已知失败（见 B.whole_word_trio），
        // 混进来只会让这个"资源/稳定性"用例重复报同一个 bug。
        bool wholeWord = !useRegex && (i % 7) == 0;
        bool caseSensitive = (i % 3) == 0;
        sf::Matcher m;
        std::string err;
        if (!sf::Matcher::build(useRegex ? "TODO \\d" : "TODO", useRegex, wholeWord, caseSensitive,
                                m, err)) {
            ++buildFail;
            continue;
        }
        for (size_t k = 0; k < docs.size(); ++k)
            m.finditer(docs[k], [&hits](size_t, size_t) { ++hits; });
    }
    DWORD ms = ::GetTickCount() - t0;
    CHECK_EQ(buildFail, 0);
    CHECK(hits > 0);
    std::printf("     %d 次 build+finditer：%lld 命中，耗时 %lu ms，工作集 前=%s 后=%s\n", kIters,
                hits, static_cast<unsigned long>(ms), memBefore.c_str(),
                workingSetMB().c_str());
}

// ---- F2 40 个 worker 并发跑同一份 200 文件目录
void f_concurrent_workers() {
    const int kFiles = 200;
    const int kWorkers = 40;
    std::string dir = P("conc");
    t_mkdir(dir);
    for (int i = 0; i < kFiles; ++i) {
        std::string body = "# header " + std::to_string(i) + "\n";
        body += "TODO 42 marker\n";
        body += std::string("需要修复一下\n");
        body += "see todo again\n";
        body += "T12O token\n";
        body += "TODO 7 TODO 8\n";
        t_write("conc\\f" + std::to_string(i) + ".txt", body);
    }

    struct Query {
        const char* text;
        bool useRegex;
        long long expectOcc;
    };
    Query queries[3];
    queries[0].text = "TODO";
    queries[0].useRegex = false;
    queries[0].expectOcc = 4LL * kFiles;  // 大小写不敏感：TODO / todo 共 4 处
    queries[1].text = CN_XU_YAO_XIU_FU;
    queries[1].useRegex = false;
    queries[1].expectOcc = 1LL * kFiles;
    queries[2].text = "T\\d{2}O";
    queries[2].useRegex = true;
    queries[2].expectOcc = 1LL * kFiles;

    // 每个 worker 把三种查询各跑一遍，结果必须完全一致
    std::vector<long long> occ(kWorkers * 3, -1);
    std::vector<long long> scanned(kWorkers * 3, -1);
    std::vector<std::string> workerError(kWorkers * 3);
    std::vector<std::thread> threads;
    for (int w = 0; w < kWorkers; ++w) {
        threads.push_back(std::thread([&, w]() {
            for (int q = 0; q < 3; ++q) {
                try {
                    sf::SearchOptions o;
                    o.root = dir;
                    o.query = queries[q].text;
                    o.useRegex = queries[q].useRegex;
                    o.workers = 2;  // 40 个并发搜索，压掉线程池规模以免爆线程
                    sf::SearchEngine eng;
                    std::string err;
                    if (!sf::SearchEngine::create(o, err, eng)) {
                        workerError[w * 3 + q] = "create: " + err;
                        continue;
                    }
                    long long n = 0;
                    sf::SearchStats st = eng.search(
                        [&n](const sf::FileHit& h) { n += h.occurrences; }, nullptr, nullptr);
                    occ[w * 3 + q] = static_cast<long long>(st.occurrences);
                    scanned[w * 3 + q] = static_cast<long long>(st.filesScanned);
                    if (!st.errors.empty())
                        workerError[w * 3 + q] = "errors=" + std::to_string(st.errors.size());
                    (void)n;
                } catch (const std::exception& e) {
                    workerError[w * 3 + q] = std::string("exception: ") + e.what();
                } catch (...) {
                    workerError[w * 3 + q] = "unknown exception";
                }
            }
        }));
    }
    for (size_t i = 0; i < threads.size(); ++i) threads[i].join();

    for (int q = 0; q < 3; ++q) {
        long long base = occ[q];
        CHECK_EQ(base, queries[q].expectOcc);
        CHECK_EQ(scanned[q], static_cast<long long>(kFiles));
        for (int w = 0; w < kWorkers; ++w) {
            CHECK_EQ(workerError[w * 3 + q].size(), static_cast<size_t>(0));
            CHECK_EQ(occ[w * 3 + q], base);
            CHECK_EQ(scanned[w * 3 + q], scanned[q]);
        }
        std::printf("     并发 %d worker × 查询 \"%s\" → occurrences=%lld\n", kWorkers,
                    queries[q].text, base);
    }
    sf::removeTree(dir);
}

}  // namespace

// ==================================================================== 注册与入口
namespace {

void registerCases() {
    // A. 文本层
    add("A.sniff_basic", a_sniff_basic);
    add("A.sniff_utf16", a_sniff_utf16);
    add("A.decode_labels", a_decode_labels);
    add("A.decode_forced", a_decode_forced);
    add("A.split_lines", a_split_lines);
    add("A.window_basic", a_window_basic);
    add("A.window_clips", a_window_clips);
    add("A.window_quirks", a_window_quirks);
    add("A.window_errors", a_window_errors);
    // B. 匹配器
    add("B.whole_word_trio", b_whole_word_trio);
    add("B.whole_word_cjk", b_whole_word_cjk);
    add("B.literal_case_and_space", b_literal_case_and_space);
    add("B.regex_basics", b_regex_basics);
    add("B.regex_lookaround", b_regex_lookaround);
    add("B.regex_empty_match", b_regex_empty_match);
    add("B.regex_invalid", b_regex_invalid);
    add("B.regex_unicode", b_regex_unicode);
    // C. 引擎
    add("C.todo_counts", c_todo_counts);
    add("C.encoding_labels", c_encoding_labels);
    add("C.chinese_query", c_chinese_query);
    add("C.option_combos", c_option_combos);
    add("C.globs", c_globs);
    add("C.recursion_and_exclude_dirs", c_recursion_and_exclude_dirs);
    add("C.size_and_binary", c_size_and_binary);
    add("C.max_files", c_max_files);
    add("C.cancel", c_cancel);
    add("C.progress_snapshot", c_progress_snapshot);
    add("C.create_errors", c_create_errors);
    add("C.walkfiles_direct", c_walkfiles_direct);
    add("C.missing_root", c_missing_root);
    add("C.repeat_stability", c_repeat_stability);
    // D. fnmatch / models
    add("D.fnmatch", d_fnmatch);
    add("D.parse_glob_list", d_parse_glob_list);
    add("D.make_excerpt", d_make_excerpt);
    add("D.default_exclude_dirs", d_default_exclude_dirs);
    // E. config / opener
    add("E.config_roundtrip", e_config_roundtrip);
    add("E.config_corrupt", e_config_corrupt);
    add("E.config_non_dict", e_config_non_dict);
    add("E.config_wrong_types", e_config_wrong_types);
    add("E.config_add_recent", e_config_add_recent);
    add("E.config_user_apps", e_config_user_apps);
    add("E.config_save_failure", e_config_save_failure);
    add("E.build_command", e_build_command);
    add("E.system_commands", e_system_commands);
    add("E.spec_and_names", e_spec_and_names);
    add("E.detect_apps", e_detect_apps);
    // F. 资源与稳定性
    add("F.matcher_stress", f_matcher_stress);
    add("F.concurrent_workers", f_concurrent_workers);
}

}  // namespace

int main(int, char**) {
    ::SetConsoleOutputCP(65001);
    ::SetConsoleCP(65001);

    registerCases();

    g_root = sf::path::join(sf::path::tempDir(),
                            "sf_native_tests_" + std::to_string(::GetCurrentProcessId()));
    std::string err;
    if (!sf::ensureDirectory(g_root, err)) {
        std::printf("无法创建临时目录 %s：%s\n", g_root.c_str(), err.c_str());
        return 1;
    }
    std::printf("临时目录：%s\n用例数：%d\n", g_root.c_str(), static_cast<int>(g_cases.size()));

    DWORD t0 = ::GetTickCount();
    int crashed = 0;
    for (size_t i = 0; i < g_cases.size(); ++i) {
        g_case = g_cases[i].name;
        int before = g_failed;
        std::printf("[RUN ] %s\n", g_case.c_str());
        try {
            g_cases[i].fn();
        } catch (const std::exception& e) {
            reportFail(0, std::string("抛出异常: ") + e.what());
            ++crashed;
        } catch (...) {
            reportFail(0, "抛出未知异常");
            ++crashed;
        }
        std::printf("[%-4s] %s\n", g_failed == before ? " OK " : "FAIL", g_case.c_str());
        std::fflush(stdout);
    }
    DWORD ms = ::GetTickCount() - t0;

    if (!g_failedList.empty()) {
        std::printf("\n---------------- 失败清单 ----------------\n");
        for (size_t i = 0; i < g_failedList.size(); ++i)
            std::printf("%2d. %s\n", static_cast<int>(i + 1), g_failedList[i].c_str());
    }
    if (!g_specList.empty()) {
        std::printf("\n-------- 发现的不一致（任务书期望 vs 实现现状）--------\n");
        for (size_t i = 0; i < g_specList.size(); ++i)
            std::printf("%2d. %s\n", static_cast<int>(i + 1), g_specList[i].c_str());
    }

    std::printf("\n用例 %d 个（异常中断 %d），耗时 %lu ms，进程内存 %s\n",
                static_cast<int>(g_cases.size()), crashed, static_cast<unsigned long>(ms),
                workingSetMB().c_str());
    std::printf("SPEC-DIFF: %d\n", g_specDiff);
    std::printf("SUMMARY: %d passed / %d failed\n", g_passed, g_failed);
    std::fflush(stdout);

    sf::removeTree(g_root);
    return g_failed;
}

// sf_unicode.cpp —— UTF-8 编解码、大小写表、Python 语义的字符类表。
//
// 为什么自带判定表而不用 CRT/Win32 现成函数：
//   * iswalnum / GetStringTypeW 依赖线程 locale，同一份代码在中文机器和英文机器上
//     "全词"边界可能不一样；
//   * 表覆盖 ASCII + 拉丁 + 希腊 + 西里尔 + 阿拉伯 + 中日韩 + 假名 + Hangul + 常用数字块，
//     在这些范围内与 Python3 的 \w / \d / \s 一致，且行为可单测、体积可控。
#include "sf_util.h"

#include <stdio.h>
#include <string.h>

#pragma comment(lib, "user32.lib")

namespace {

// ---------------------------------------------------------------- 大小写表（首次用到时构建）
//
// 用 CharLowerW/CharUpperW 预生成整个 BMP：构建几毫秒，之后纯数组查表。
// ⚠ 必须用"函数内 static 初始化"：worker 线程会并发调用 cpToLower，
//   自己写 `if (!t.empty()) return; t.resize(...)` 会两个线程同时构建 → 堆损坏（实测 0xC0000005）。
//   C++11 规定函数内 static 的初始化是线程安全的，交给编译器保证。
// Python 的 re.IGNORECASE 用"完全折叠"（ß<->ss、长 s<->s），这里用"简单小写"：
// ASCII、拉丁重音、希腊、西里尔、全角全部一致，差异只落在 ß/ſ 这类罕见字符上。
std::vector<uint32_t> buildCaseTable(bool lower) {
    std::vector<uint32_t> t(0x10000);
    wchar_t buf[2];
    wchar_t upBuf[2];
    for (uint32_t cp = 0; cp < 0x10000; ++cp) {
        buf[0] = static_cast<wchar_t>(cp);
        buf[1] = 0;
        upBuf[0] = static_cast<wchar_t>(cp);
        upBuf[1] = 0;
        t[cp] = cp;
        if (lower) {
            if (::CharLowerW(buf) != nullptr && buf[0]) t[cp] = static_cast<uint32_t>(buf[0]);
        } else {
            if (::CharUpperW(upBuf) != nullptr && upBuf[0]) t[cp] = static_cast<uint32_t>(upBuf[0]);
        }
    }
    return t;
}

const std::vector<uint32_t>& lowerTable() {
    static const std::vector<uint32_t> t = buildCaseTable(true);
    return t;
}
const std::vector<uint32_t>& upperTable() {
    static const std::vector<uint32_t> t = buildCaseTable(false);
    return t;
}

struct Range {
    uint32_t lo, hi;
};

bool inTable(uint32_t cp, const Range* tbl, size_t n) {
    size_t l = 0, r = n;
    while (l < r) {
        size_t m = (l + r) / 2;
        if (cp < tbl[m].lo) r = m;
        else if (cp > tbl[m].hi) l = m + 1;
        else return true;
    }
    return false;
}

// Python 的 \w ：字母 L* + 数字 N* + 下划线
const Range kWord[] = {
    {0x0030, 0x0039}, {0x0041, 0x005A}, {0x005F, 0x005F}, {0x0061, 0x007A}, {0x00AA, 0x00AA},
    {0x00B2, 0x00B3}, {0x00B5, 0x00B5}, {0x00B9, 0x00BA}, {0x00BC, 0x00BE}, {0x00C0, 0x00D6},
    {0x00D8, 0x00F6}, {0x00F8, 0x02B8}, {0x02C0, 0x02C1}, {0x02E0, 0x02E4}, {0x0300, 0x036F},
    {0x037A, 0x037A}, {0x0386, 0x0386}, {0x0388, 0x038A}, {0x038C, 0x038C}, {0x038E, 0x03A1},
    {0x03A3, 0x03F5}, {0x03F7, 0x0481}, {0x048A, 0x052F}, {0x0531, 0x0556}, {0x0559, 0x0559},
    {0x0561, 0x0587}, {0x05D0, 0x05EA}, {0x05F0, 0x05F2}, {0x0620, 0x064A}, {0x0660, 0x0669},
    {0x066E, 0x06D3}, {0x06E5, 0x06E8}, {0x06EE, 0x06FC}, {0x0710, 0x0710}, {0x0712, 0x072F},
    {0x074D, 0x07A5}, {0x0904, 0x0939}, {0x0958, 0x0961}, {0x0966, 0x096F}, {0x0985, 0x098C},
    {0x0993, 0x09A8}, {0x09DC, 0x09DF}, {0x09E6, 0x09EF}, {0x0A05, 0x0A0A}, {0x0A59, 0x0A5C},
    {0x0A66, 0x0A6F}, {0x0A85, 0x0A8D}, {0x0B82, 0x0B83}, {0x0C05, 0x0C0C}, {0x0E01, 0x0E30},
    {0x0E32, 0x0E33}, {0x0E40, 0x0E46}, {0x0E50, 0x0E59}, {0x10A0, 0x10FF}, {0x1100, 0x11FF},
    {0x1200, 0x137C}, {0x1401, 0x166C}, {0x1681, 0x169A}, {0x16A0, 0x16EA}, {0x1780, 0x17B3},
    {0x1820, 0x1848}, {0x18B0, 0x18F5}, {0x1900, 0x191E}, {0x1A20, 0x1A54}, {0x1C00, 0x1C23},
    {0x1C40, 0x1C49}, {0x1D00, 0x1DBF}, {0x1E00, 0x1F15}, {0x1F18, 0x1F1D}, {0x1F20, 0x1F45},
    {0x1F48, 0x1F4D}, {0x1F50, 0x1F57}, {0x1F59, 0x1F59}, {0x1F5B, 0x1F5B}, {0x1F5D, 0x1F5D},
    {0x1F5F, 0x1F7D}, {0x1F80, 0x1FB4}, {0x1FB6, 0x1FBC}, {0x1FC2, 0x1FC4}, {0x1FC6, 0x1FCC},
    {0x1FD0, 0x1FD3}, {0x1FD6, 0x1FDB}, {0x1FE0, 0x1FEC}, {0x1FF2, 0x1FF4}, {0x1FF6, 0x1FFC},
    {0x207F, 0x2089}, {0x2090, 0x209C}, {0x210A, 0x2113}, {0x212A, 0x212D}, {0x212F, 0x2139},
    {0x2160, 0x2188}, {0x2C00, 0x2C2E}, {0x2C30, 0x2C5E}, {0x2C60, 0x2CE4}, {0x2E80, 0x2E99},
    {0x2E9B, 0x2EF3}, {0x2F00, 0x2FD5}, {0x2FF0, 0x2FFB}, {0x3005, 0x3007}, {0x3021, 0x3029},
    {0x3031, 0x3035}, {0x3038, 0x303C}, {0x3041, 0x3096}, {0x3099, 0x30FF}, {0x3105, 0x312F},
    {0x3131, 0x318E}, {0x31A0, 0x31BA}, {0x31F0, 0x3218}, {0x3220, 0x322C}, {0x3250, 0x32CD},
    {0x32D0, 0x32FE}, {0x3300, 0x33FF}, {0x3400, 0x4DBF}, {0x4E00, 0x9FFF}, {0xA000, 0xA48C},
    {0xA4D0, 0xA4FD}, {0xA500, 0xA62B}, {0xA640, 0xA66F}, {0xA680, 0xA69C}, {0xA6A0, 0xA6E5},
    {0xA700, 0xA7C0}, {0xA840, 0xA877}, {0xA882, 0xA8B3}, {0xA8D0, 0xA8D9}, {0xA900, 0xA925},
    {0xA930, 0xA946}, {0xA960, 0xA97C}, {0xA984, 0xA9B2}, {0xA9D0, 0xA9D9}, {0xAA00, 0xAA36},
    {0xAA40, 0xAA4D}, {0xAA50, 0xAA59}, {0xAA60, 0xAA76}, {0xAA80, 0xAABF}, {0xAAC0, 0xAAC2},
    {0xAB01, 0xAB06}, {0xAB09, 0xAB0E}, {0xAB20, 0xAB26}, {0xAB30, 0xAB5A}, {0xAB70, 0xABBF},
    {0xAC00, 0xD7A3}, {0xD7B0, 0xD7C6}, {0xD7CB, 0xD7FB}, {0xF900, 0xFA6D}, {0xFA70, 0xFAD9},
    {0xFB00, 0xFB06}, {0xFB13, 0xFB17}, {0xFB1F, 0xFB28}, {0xFB2A, 0xFB36}, {0xFB38, 0xFB3C},
    {0xFB40, 0xFB41}, {0xFB43, 0xFB44}, {0xFB46, 0xFB4F}, {0xFB50, 0xFBB1}, {0xFBD3, 0xFD3D},
    {0xFD50, 0xFD8F}, {0xFD92, 0xFDC7}, {0xFDF0, 0xFDFB}, {0xFE70, 0xFE74}, {0xFE76, 0xFEFC},
    {0xFF10, 0xFF19}, {0xFF21, 0xFF3A}, {0xFF41, 0xFF5A}, {0xFF66, 0xFF6D}, {0xFF6F, 0xFFDC},
    {0x10000, 0x1000C}, {0x10300, 0x1031E}, {0x10330, 0x1034A}, {0x10428, 0x1049D},
    {0x104A0, 0x104A9}, {0x10A60, 0x10A9F}, {0x11003, 0x11037}, {0x11000, 0x11046},
    {0x11103, 0x1113F}, {0x11182, 0x111D9}, {0x11680, 0x116C9}, {0x118A0, 0x118E9},
    {0x13000, 0x1342E}, {0x14400, 0x14646}, {0x16800, 0x16A38}, {0x16F00, 0x16F4A},
    {0x16F50, 0x16F87}, {0x1D400, 0x1D6A5}, {0x1D6C0, 0x1D7CB}, {0x1D7CE, 0x1DAFF},
    {0x1E800, 0x1E8C4}, {0x1E900, 0x1E943}, {0x20000, 0x2A6DF}, {0x2A700, 0x2EBEF},
    {0x2F800, 0x2FA1D}, {0x30000, 0x31349},
};

// Python 的 \d ：Nd
const Range kDigit[] = {
    {0x0030, 0x0039}, {0x0660, 0x0669}, {0x06F0, 0x06F9}, {0x0966, 0x096F}, {0x09E6, 0x09EF},
    {0x0A66, 0x0A6F}, {0x0AE6, 0x0AEF}, {0x0B66, 0x0B6F}, {0x0BE6, 0x0BEF}, {0x0C66, 0x0C6F},
    {0x0CE6, 0x0CEF}, {0x0DE6, 0x0DEF}, {0x0E50, 0x0E59}, {0x0ED0, 0x0ED9}, {0x0F20, 0x0F29},
    {0x1040, 0x1049}, {0x17E0, 0x17E9}, {0x1810, 0x1819}, {0x1946, 0x194F}, {0x1B50, 0x1B59},
    {0x1C40, 0x1C49}, {0xA620, 0xA629}, {0xA8D0, 0xA8D9}, {0xA900, 0xA909}, {0xABF0, 0xABF9},
    {0xFF10, 0xFF19}, {0x104A0, 0x104A9}, {0x11066, 0x1106F}, {0x1D7CE, 0x1D7FF},
};

// \s 与 str.strip()：Unicode White_Space（含 C1 控制符，Python 也视作空白）
const Range kSpace[] = {
    {0x001C, 0x001F}, {0x0020, 0x0020}, {0x0085, 0x0085}, {0x00A0, 0x00A0}, {0x1680, 0x1680},
    {0x2000, 0x200A}, {0x2028, 0x2029}, {0x202F, 0x202F}, {0x205F, 0x205F}, {0x3000, 0x3000},
};

}  // namespace

namespace sf {

// ---------------------------------------------------------------- UTF-16 边界转换
//
// 核心层不碰 Win32，只在调用 API 的地方转 UTF-16。非法字节交给系统按替换符处理。

std::wstring utf8ToUtf16(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring w(static_cast<size_t>(n), 0);
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &w[0], n);
    return w;
}

std::string utf16ToUtf8(const std::wstring& s) {
    if (s.empty()) return std::string();
    int n = ::WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0,
                                  nullptr, nullptr);
    if (n <= 0) return std::string();
    std::string out(static_cast<size_t>(n), 0);
    ::WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &out[0], n, nullptr,
                          nullptr);
    return out;
}

// ---------------------------------------------------------------- UTF-8

void utf8Append(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.append(reinterpret_cast<const char*>(kReplacementUtf8), 3);
    }
}

uint32_t utf8Next(const std::string& s, size_t& i) {
    if (i >= s.size()) {
        i = s.size();
        return 0;
    }
    unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) {
        ++i;
        return c;
    }
    size_t extra;
    uint32_t cp;
    if ((c & 0xE0) == 0xC0) { extra = 1; cp = c & 0x1F; }
    else if ((c & 0xF0) == 0xE0) { extra = 2; cp = c & 0x0F; }
    else if ((c & 0xF8) == 0xF0) { extra = 3; cp = c & 0x07; }
    else { ++i; return kReplacement; }
    if (i + extra >= s.size()) {
        i = s.size();
        return kReplacement;
    }
    for (size_t k = 1; k <= extra; ++k) {
        unsigned char cc = static_cast<unsigned char>(s[i + k]);
        if ((cc & 0xC0) != 0x80) {
            i = i + k;
            return kReplacement;
        }
        cp = (cp << 6) | (cc & 0x3F);
    }
    i += extra + 1;
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return kReplacement;
    return cp;
}

size_t utf8Length(const std::string& s) {
    size_t n = 0, i = 0;
    while (i < s.size()) {
        utf8Next(s, i);
        ++n;
    }
    return n;
}

size_t utf8ByteOffset(const std::string& s, size_t idx) {
    size_t n = 0, i = 0;
    while (i < s.size() && n < idx) {
        utf8Next(s, i);
        ++n;
    }
    return i;
}

std::string utf8Substr(const std::string& s, size_t from, size_t to) {
    if (to < from) to = from;
    size_t a = utf8ByteOffset(s, from);
    size_t b = utf8ByteOffset(s, to);
    if (a > s.size()) a = s.size();
    if (b > s.size()) b = s.size();
    if (b < a) b = a;
    return s.substr(a, b - a);
}

bool utf8DecodeStrict(const char* data, size_t len, std::u32string& out) {
    out.clear();
    out.reserve(len);
    const unsigned char* p = reinterpret_cast<const unsigned char*>(data);
    size_t i = 0;
    while (i < len) {
        unsigned char c = p[i];
        if (c < 0x80) {
            out.push_back(static_cast<char32_t>(c));
            ++i;
            continue;
        }
        uint32_t cp;
        size_t extra;
        if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
        else return false;
        if (i + extra >= len) return false;
        for (size_t k = 1; k <= extra; ++k) {
            unsigned char cc = p[i + k];
            if ((cc & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (cc & 0x3F);
        }
        // 过长编码 / 越界 / 代理区：Python 一律拒绝
        if (extra == 1 && cp < 0x80) return false;
        if (extra == 2 && cp < 0x800) return false;
        if (extra == 3 && cp < 0x10000) return false;
        if (cp > 0x10FFFF) return false;
        if (cp >= 0xD800 && cp <= 0xDFFF) return false;
        out.push_back(static_cast<char32_t>(cp));
        i += extra + 1;
    }
    return true;
}

void utf8DecodeReplace(const char* data, size_t len, std::u32string& out) {
    out.clear();
    out.reserve(len);
    const unsigned char* p = reinterpret_cast<const unsigned char*>(data);
    size_t i = 0;
    while (i < len) {
        unsigned char c = p[i];
        if (c < 0x80) {
            out.push_back(static_cast<char32_t>(c));
            ++i;
            continue;
        }
        uint32_t cp;
        size_t extra;
        if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
        else { out.push_back(kReplacement); ++i; continue; }
        bool ok = (i + extra < len);
        for (size_t k = 1; ok && k <= extra; ++k) {
            unsigned char cc = p[i + k];
            if ((cc & 0xC0) != 0x80) ok = false;
            else cp = (cp << 6) | (cc & 0x3F);
        }
        if (ok && ((extra == 1 && cp < 0x80) || (extra == 2 && cp < 0x800) ||
                   (extra == 3 && cp < 0x10000) || cp > 0x10FFFF ||
                   (cp >= 0xD800 && cp <= 0xDFFF)))
            ok = false;
        if (!ok) {
            // Python errors="replace"：坏序列里每个字节各产出一个 U+FFFD
            out.push_back(kReplacement);
            for (size_t k = 1; k <= extra && i + k < len; ++k) {
                if ((p[i + k] & 0xC0) != 0x80) break;
                out.push_back(kReplacement);
                ++i;
            }
            ++i;
            continue;
        }
        out.push_back(static_cast<char32_t>(cp));
        i += extra + 1;
    }
}

std::u32string utf8ToU32(const std::string& s) {
    std::u32string out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) out.push_back(utf8Next(s, i));
    return out;
}

std::string u32ToUtf8(const std::u32string& s) {
    std::string out;
    out.reserve(s.size());
    for (char32_t cp : s) utf8Append(out, cp);
    return out;
}

// ---------------------------------------------------------------- 大小写

uint32_t cpToLower(uint32_t cp) {
    if (cp < 0x80) return (cp >= 'A' && cp <= 'Z') ? cp + 32 : cp;
    if (cp < 0x10000) return lowerTable()[cp];
    // 补充平面：拼成代理对就地小写，再把结果读回一个码点
    wchar_t buf[4] = {0, 0, 0, 0};
    uint32_t v = cp - 0x10000;
    buf[0] = static_cast<wchar_t>(0xD800 + (v >> 10));
    buf[1] = static_cast<wchar_t>(0xDC00 + (v & 0x3FF));
    if (::CharLowerW(buf) == nullptr || !buf[0]) return cp;
    std::string u8 = utf16ToUtf8(std::wstring(buf));
    size_t i = 0;
    uint32_t got = utf8Next(u8, i);
    return got ? got : cp;
}

uint32_t cpToUpper(uint32_t cp) {
    if (cp < 0x80) return (cp >= 'a' && cp <= 'z') ? cp - 32 : cp;
    if (cp < 0x10000) return upperTable()[cp];
    return cp;
}

std::string utf8Lower(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) utf8Append(out, cpToLower(utf8Next(s, i)));
    return out;
}

// ---------------------------------------------------------------- 字符类

bool isWordCp(uint32_t cp) {
    if (cp < 0x80)
        return (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z') ||
               (cp >= '0' && cp <= '9') || cp == '_';
    return inTable(cp, kWord, sizeof(kWord) / sizeof(kWord[0]));
}

bool isDigitCp(uint32_t cp) {
    if (cp < 0x80) return cp >= '0' && cp <= '9';
    return inTable(cp, kDigit, sizeof(kDigit) / sizeof(kDigit[0]));
}

bool isSpaceCp(uint32_t cp) {
    if (cp >= 0x09 && cp <= 0x0D) return true;
    if (cp < 0x1C) return false;
    return inTable(cp, kSpace, sizeof(kSpace) / sizeof(kSpace[0]));
}

bool isSpaceForStrip(uint32_t cp) { return isSpaceCp(cp); }

bool isUpperCp(uint32_t cp) {
    if (cp < 0x80) return cp >= 'A' && cp <= 'Z';
    return cpToLower(cp) != cp;
}

bool isLowerCp(uint32_t cp) {
    if (cp < 0x80) return cp >= 'a' && cp <= 'z';
    return cpToUpper(cp) != cp;
}

std::u32string u32Strip(const std::u32string& s) {
    size_t a = 0, b = s.size();
    while (a < b && isSpaceForStrip(s[a])) ++a;
    while (b > a && isSpaceForStrip(s[b - 1])) --b;
    return s.substr(a, b - a);
}

std::string utf8Strip(const std::string& s) { return u32ToUtf8(u32Strip(utf8ToU32(s))); }

}  // namespace sf

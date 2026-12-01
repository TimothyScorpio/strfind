// sf_text.cpp —— 编码识别 / 二进制探测 / 拆行 / 上下文窗口（sf_text.h 的实现）。
//
// 与 strfind/textutil.py 的行为逐条对齐（含怪癖），因为 --cli --json 要和 Python 版差分比对。
#include "sf_text.h"
#include "sf_i18n.h"

#include <string.h>

#include "sf_util.h"

namespace sf {
namespace text {
namespace {

struct BomEntry {
    const char* bytes;
    size_t len;
    const char* enc;
};

// 顺序很重要：UTF-32-LE 的 BOM 以 UTF-16-LE 的 BOM 开头，必须先判 UTF-32
const BomEntry kBoms[] = {
    {"\xFF\xFE\x00\x00", 4, "utf-32-le"},
    {"\x00\x00\xFE\xFF", 4, "utf-32-be"},
    {"\xEF\xBB\xBF", 3, "utf-8-sig"},
    {"\xFF\xFE", 2, "utf-16-le"},
    {"\xFE\xFF", 2, "utf-16-be"},
};

// 文本里允许出现的控制字符：\t \n \v \f \r
bool allowedCtrl(unsigned char b) { return b == 9 || b == 10 || b == 11 || b == 12 || b == 13; }

// cp1252 的 0x80-0x9F；0 表示 Python 里"该字节未定义"→ 解码失败
const uint16_t kCp1252High[32] = {
    0x20AC, 0,      0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0,      0x017D, 0,
    0,      0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0,      0x017E, 0x0178,
};

// 无 BOM 的 UTF-16/32 文本：NUL 集中在固定奇偶位，另一半基本可打印。
// Windows 上不少日志 / PowerShell 输出是无 BOM 的 UTF-16，若一律按二进制跳过，
// 这些文件永远搜不到（NUL 是 UTF-16 里 ASCII 字符的高位字节，不是二进制证据）。
bool utf16ish(const unsigned char* data, size_t len) {
    size_t n = len < 512 ? len : 512;
    if (n < 8) return false;
    size_t nul = 0, even = 0, odd = 0;
    for (size_t i = 0; i < n; ++i) {
        if (data[i] != 0) continue;
        ++nul;
        if (i % 2 == 0) ++even;
        else ++odd;
    }
    if (nul < 4) return false;
    size_t majority = even > odd ? even : odd;
    if (static_cast<double>(majority) / static_cast<double>(nul) < 0.9) return false;
    size_t parity = (even >= odd) ? 0 : 1;  // NUL 所在的那个字节是高位字节
    size_t otherCount = 0, printable = 0;
    for (size_t i = parity ^ 1; i < n; i += 2) {
        unsigned char b = data[i];
        ++otherCount;
        if ((b >= 0x20 && b < 0x7F) || b == 9 || b == 10 || b == 13) ++printable;
    }
    if (otherCount == 0) return false;
    return static_cast<double>(printable) / static_cast<double>(otherCount) >= 0.85;
}

bool hasBom(const unsigned char* data, size_t len) {
    for (const BomEntry& b : kBoms) {
        if (len >= b.len && memcmp(data, b.bytes, b.len) == 0) return true;
    }
    return false;
}

// ---------------------------------------------------------------- 各编码的严格解码

bool decodeUtf8(const unsigned char* p, size_t len, std::string& out) {
    std::u32string u;
    if (!utf8DecodeStrict(reinterpret_cast<const char*>(p), len, u)) return false;
    out = u32ToUtf8(u);
    return true;
}

bool decodeUtf16(const unsigned char* p, size_t len, bool bigEndian, std::string& out) {
    if (len % 2 != 0) return false;
    std::u32string u;
    u.reserve(len / 2);
    size_t i = 0;
    while (i + 1 < len) {
        uint32_t hi = bigEndian ? (static_cast<uint32_t>(p[i]) << 8) | p[i + 1]
                                : (static_cast<uint32_t>(p[i + 1]) << 8) | p[i];
        i += 2;
        if (hi >= 0xD800 && hi <= 0xDBFF) {
            if (i + 1 >= len) return false;
            uint32_t lo = bigEndian ? (static_cast<uint32_t>(p[i]) << 8) | p[i + 1]
                                    : (static_cast<uint32_t>(p[i + 1]) << 8) | p[i];
            i += 2;
            if (lo < 0xDC00 || lo > 0xDFFF) return false;
            u.push_back(static_cast<char32_t>(0x10000 + ((hi - 0xD800) << 10) + (lo - 0xDC00)));
        } else if (hi >= 0xDC00 && hi <= 0xDFFF) {
            return false;  // 落单的低代理
        } else {
            u.push_back(static_cast<char32_t>(hi));
        }
    }
    out = u32ToUtf8(u);
    return true;
}

bool decodeUtf32(const unsigned char* p, size_t len, bool bigEndian, std::string& out) {
    if (len % 4 != 0) return false;
    std::u32string u;
    u.reserve(len / 4);
    for (size_t i = 0; i + 3 < len; i += 4) {
        uint32_t cp;
        if (bigEndian)
            cp = (static_cast<uint32_t>(p[i]) << 24) | (static_cast<uint32_t>(p[i + 1]) << 16) |
                 (static_cast<uint32_t>(p[i + 2]) << 8) | p[i + 3];
        else
            cp = (static_cast<uint32_t>(p[i + 3]) << 24) | (static_cast<uint32_t>(p[i + 2]) << 16) |
                 (static_cast<uint32_t>(p[i + 1]) << 8) | p[i];
        if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
        u.push_back(static_cast<char32_t>(cp));
    }
    out = u32ToUtf8(u);
    return true;
}

bool decodeCp1252(const unsigned char* p, size_t len, std::string& out) {
    out.clear();
    out.reserve(len);
    for (size_t i = 0; i < len; ++i) {
        unsigned char b = p[i];
        if (b < 0x80) {
            out.push_back(static_cast<char>(b));
        } else if (b < 0xA0) {
            uint16_t cp = kCp1252High[b - 0x80];
            if (cp == 0) return false;  // Python 里这些字节未定义 → UnicodeDecodeError
            utf8Append(out, cp);
        } else {
            utf8Append(out, b);
        }
    }
    return true;
}

bool decodeLatin1(const unsigned char* p, size_t len, std::string& out) {
    out.clear();
    out.reserve(len);
    for (size_t i = 0; i < len; ++i) {
        unsigned char b = p[i];
        if (b < 0x80) out.push_back(static_cast<char>(b));
        else utf8Append(out, b);
    }
    return true;
}

bool decodeAscii(const unsigned char* p, size_t len, std::string& out) {
    for (size_t i = 0; i < len; ++i)
        if (p[i] >= 0x80) return false;
    out.assign(reinterpret_cast<const char*>(p), len);
    return true;
}

// 调 Windows 代码页解码（GB18030=54936 / GBK=936）。
// 必须先用 validGb 做结构校验：MultiByteToWideChar 不带 MB_ERR_INVALID_CHARS 时
// 会把非法字节静默换成 "?"，而 Python 的 codec 是**报错**，两者语义不同。
bool decodeCodePage(const unsigned char* p, size_t len, UINT cp, std::string& out) {
    if (len == 0) {
        out.clear();
        return true;
    }
    int wn = ::MultiByteToWideChar(cp, 0, reinterpret_cast<const char*>(p), (int)len, nullptr, 0);
    if (wn <= 0) return false;
    std::wstring w(static_cast<size_t>(wn), 0);
    if (::MultiByteToWideChar(cp, 0, reinterpret_cast<const char*>(p), (int)len, &w[0], wn) <= 0)
        return false;
    out = utf16ToUtf8(w);
    return true;
}

// GB18030 / GBK 的字节结构校验：1 字节 ASCII；2 字节 lead 0x81-0xFE + trail 0x40-0FE(去 0x7F)；
// 4 字节（仅 GB18030）lead + 0x30-0x39 + 0x81-0xFE + 0x30-0x39。
bool validGb(const unsigned char* p, size_t len, bool allow4) {
    size_t i = 0;
    while (i < len) {
        unsigned char b = p[i];
        if (b < 0x80) {
            ++i;
            continue;
        }
        if (b < 0x81 || b > 0xFE) return false;
        if (i + 1 >= len) return false;
        unsigned char b1 = p[i + 1];
        if (allow4 && b1 >= 0x30 && b1 <= 0x39) {
            if (i + 3 >= len) return false;
            unsigned char b2 = p[i + 2], b3 = p[i + 3];
            if (b2 < 0x81 || b2 > 0xFE) return false;
            if (b3 < 0x30 || b3 > 0x39) return false;
            i += 4;
            continue;
        }
        if (b1 >= 0x40 && b1 <= 0xFE && b1 != 0x7F) {
            i += 2;
            continue;
        }
        return false;
    }
    return true;
}

bool decodeGb18030(const unsigned char* p, size_t len, std::string& out) {
    if (!validGb(p, len, true)) return false;
    return decodeCodePage(p, len, 54936, out);
}

bool decodeGbk(const unsigned char* p, size_t len, std::string& out) {
    if (!validGb(p, len, false)) return false;
    return decodeCodePage(p, len, 936, out);
}

// 归一化编码名：小写并去掉 '-' 与 '_'（对齐 Python 的 codec 别名查找宽松度）
std::string normCodecName(const std::string& raw) {
    std::string s;
    for (size_t i = 0; i < raw.size(); ++i) {
        char c = raw[i];
        if (c == '-' || c == '_' || c == ' ') continue;
        s.push_back(static_cast<char>(tolower(static_cast<unsigned char>(c))));
    }
    return s;
}

// 按编码名解码；未知编码名返回 false（对齐 Python LookupError → 回退自动探测）
bool decodeByCodec(const std::string& codecRaw, const std::string& data, std::string& outText) {
    const unsigned char* p = reinterpret_cast<const unsigned char*>(data.data());
    size_t len = data.size();
    std::string enc = normCodecName(codecRaw);
    if (enc == "utf8") return decodeUtf8(p, len, outText);
    if (enc == "utf8sig") {
        if (!decodeUtf8(p, len, outText)) return false;
        return true;
    }
    if (enc == "utf16") {
        if (len >= 2 && p[0] == 0xFF && p[1] == 0xFE) return decodeUtf16(p + 2, len - 2, false, outText);
        if (len >= 2 && p[0] == 0xFE && p[1] == 0xFF) return decodeUtf16(p + 2, len - 2, true, outText);
        return decodeUtf16(p, len, false, outText);  // Python 无 BOM 会报错，这里按 LE 处理
    }
    if (enc == "utf16le") return decodeUtf16(p, len, false, outText);
    if (enc == "utf16be") return decodeUtf16(p, len, true, outText);
    if (enc == "utf32") {
        if (len >= 4 && p[0] == 0xFF && p[1] == 0xFE && p[2] == 0 && p[3] == 0)
            return decodeUtf32(p + 4, len - 4, false, outText);
        if (len >= 4 && p[0] == 0 && p[1] == 0 && p[2] == 0xFE && p[3] == 0xFF)
            return decodeUtf32(p + 4, len - 4, true, outText);
        return decodeUtf32(p, len, false, outText);
    }
    if (enc == "utf32le") return decodeUtf32(p, len, false, outText);
    if (enc == "utf32be") return decodeUtf32(p, len, true, outText);
    if (enc == "gb18030" || enc == "cp10008" || enc == "gbk") {
        // gbk / gb2312 在 Python 里是更严格的子集，这里统一按 GB18030 处理（实测中文一致）
        return decodeGb18030(p, len, outText);
    }
    if (enc == "cp1252" || enc == "windows1252" || enc == "ansi1252" || enc == "xcp1252")
        return decodeCp1252(p, len, outText);
    if (enc == "latin1" || enc == "iso88591" || enc == "88591" || enc == "cp819" ||
        enc == "latin")
        return decodeLatin1(p, len, outText);
    if (enc == "ascii" || enc == "usascii" || enc == "646") return decodeAscii(p, len, outText);
    return false;  // 未知编码名
}

// 剥掉解码结果开头的 BOM 字符（Python 各处都会做一次）
void stripLeadingBom(std::string& utf8Text) {
    if (utf8Text.size() >= 3 && static_cast<unsigned char>(utf8Text[0]) == 0xEF &&
        static_cast<unsigned char>(utf8Text[1]) == 0xBB &&
        static_cast<unsigned char>(utf8Text[2]) == 0xBF) {
        utf8Text.erase(0, 3);
    }
}

}  // namespace

// ---------------------------------------------------------------- 二进制探测

bool sniffIsBinary(const char* raw, size_t len) {
    const unsigned char* data = reinterpret_cast<const unsigned char*>(raw);
    if (len == 0) return false;
    if (hasBom(data, len)) return false;
    const size_t scan = len < kSniffSize ? len : kSniffSize;
    bool hasNul = false;
    for (size_t i = 0; i < scan; ++i) {
        if (data[i] == 0) {
            hasNul = true;
            break;
        }
    }
    if (hasNul) return !utf16ish(data, len);
    size_t weird = 0;
    for (size_t i = 0; i < scan; ++i) {
        unsigned char b = data[i];
        if ((b < 0x20 && !allowedCtrl(b)) || b == 0x7F) ++weird;
    }
    return static_cast<double>(weird) / static_cast<double>(scan > 0 ? scan : 1) > 0.30;
}

// ---------------------------------------------------------------- 解码

void decodeBytes(const std::string& data, const std::string* forced, std::string& outText,
                 std::string& outEnc) {
    if (forced && !forced->empty()) {
        std::string text;
        if (decodeByCodec(*forced, data, text)) {
            std::string enc = normCodecName(*forced);
            if ((enc == "utf8" || enc == "utf8sig")) stripLeadingBom(text);
            outText = text;
            outEnc = *forced;  // forced 成功时编码标签原样返回
            return;
        }
        // 解码失败 / 未知编码名 → 继续自动探测
    }

    const unsigned char* p = reinterpret_cast<const unsigned char*>(data.data());
    size_t len = data.size();
    for (const BomEntry& b : kBoms) {
        if (len < b.len || memcmp(p, b.bytes, b.len) != 0) continue;
        std::string text;
        bool ok = false;
        const unsigned char* body = p + b.len;
        size_t blen = len - b.len;
        if (strcmp(b.enc, "utf-8-sig") == 0) ok = decodeUtf8(body, blen, text);
        else if (strcmp(b.enc, "utf-16-le") == 0) ok = decodeUtf16(body, blen, false, text);
        else if (strcmp(b.enc, "utf-16-be") == 0) ok = decodeUtf16(body, blen, true, text);
        else if (strcmp(b.enc, "utf-32-le") == 0) ok = decodeUtf32(body, blen, false, text);
        else if (strcmp(b.enc, "utf-32-be") == 0) ok = decodeUtf32(body, blen, true, text);
        if (ok) {
            stripLeadingBom(text);
            outText = text;
            outEnc = b.enc;
            return;
        }
        break;  // 与 Python 一致：BOM 命中但解码失败，跳出 BOM 分支再走候选链
    }

    if (decodeUtf8(p, len, outText)) {
        outEnc = "utf-8";
        return;
    }
    if (decodeGb18030(p, len, outText)) {
        outEnc = "gb18030";
        return;
    }
    if (decodeCp1252(p, len, outText)) {
        outEnc = "cp1252";
        return;
    }
    std::u32string repl;
    utf8DecodeReplace(reinterpret_cast<const char*>(p), len, repl);
    outText = u32ToUtf8(repl);
    outEnc = "utf-8?";
}

// ---------------------------------------------------------------- 拆行

// 在 UTF-8 字节域切分是安全的：0x0A / 0x0D 不可能出现在多字节序列的中间。
// 规则与 Python 的 replace("\r\n","\n").replace("\r","\n").split("\n") + 去尾部空元素等价。
std::vector<std::string> splitLines(const std::string& t) {
    std::vector<std::string> lines;
    if (t.empty()) return lines;
    std::string cur;
    const size_t n = t.size();
    for (size_t i = 0; i < n;) {
        char c = t[i];
        if (c == 10 /* \n */) {
            lines.push_back(cur);
            cur.clear();
            ++i;
        } else if (c == 13 /* \r */) {
            lines.push_back(cur);
            cur.clear();
            ++i;
            if (i < n && t[i] == 10) ++i;  // \r\n 只算一个换行
        } else {
            cur.push_back(c);
            ++i;
        }
    }
    // 文本以换行结尾时，最后一段是空的，Python 会把它去掉
    if (!cur.empty()) lines.push_back(cur);
    return lines;
}

// ---------------------------------------------------------------- 读文件

ReadResult readLines(const std::string& path, const std::string* forced,
                     const int64_t* maxBytes) {
    ReadResult r;
    int64_t size = fileSize(path);
    if (size < 0) {
        DWORD e = ::GetLastError();
        r.ok = false;
        r.osError = osErrorMessage(e);
        r.errorKind = (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND)
                          ? 1
                          : (e == ERROR_ACCESS_DENIED ? 2 : 3);
        return r;
    }
    std::string data;
    bool truncated = false;
    if (maxBytes && size > *maxBytes) {
        if (!readWholeFile(path, data, *maxBytes)) {
            DWORD e = ::GetLastError();
            r.ok = false;
            r.osError = osErrorMessage(e);
            r.errorKind = e == ERROR_ACCESS_DENIED ? 2 : 3;
            return r;
        }
        truncated = true;
    } else {
        if (!readWholeFile(path, data)) {
            DWORD e = ::GetLastError();
            r.ok = false;
            r.osError = osErrorMessage(e);
            r.errorKind = e == ERROR_ACCESS_DENIED ? 2 : 3;
            return r;
        }
    }
    std::string text, enc;
    decodeBytes(data, forced, text, enc);
    if (truncated) {
        // 截断可能把最后一行切成半截，丢掉以免行号/内容误导用户
        size_t cut = text.rfind(10 /* \n */);
        if (cut != std::string::npos) text = text.substr(0, cut);
    }
    r.lines = splitLines(text);
    r.encoding = enc;
    r.bytesRead = static_cast<int64_t>(data.size());
    r.truncated = truncated;
    return r;
}

// ---------------------------------------------------------------- LRU 缓存

TextCache::TextCache(int capacity) : capacity_(capacity > 0 ? capacity : 1) {}

ReadResult TextCache::lines(const std::string& path, const std::string* forced,
                            const int64_t* maxBytes) {
    std::string key = path::abspath(path);
    uint64_t stamp = 0;
    int64_t sz = fileSize(path);
    bool stampable = lastWriteStamp(path, stamp) && sz >= 0;
    if (!forced && !maxBytes && stampable) {
        for (size_t i = 0; i < data_.size(); ++i) {
            if (data_[i].first != key) continue;
            if (data_[i].second.stamp == stamp && data_[i].second.size == sz) {
                // 命中：移到最新使用位置
                for (size_t j = 0; j < order_.size(); ++j) {
                    if (order_[j] == key) {
                        order_.erase(order_.begin() + j);
                        break;
                    }
                }
                order_.push_back(key);
                return data_[i].second.result;
            }
            break;
        }
    }
    ReadResult res = readLines(path, forced, maxBytes);
    if (!forced && !maxBytes && stampable && res.ok) {
        Entry e;
        e.stamp = stamp;
        e.size = sz;
        e.result = res;
        for (size_t i = 0; i < data_.size(); ++i) {
            if (data_[i].first == key) {
                data_[i].second = e;
                for (size_t j = 0; j < order_.size(); ++j) {
                    if (order_[j] == key) {
                        order_.erase(order_.begin() + j);
                        break;
                    }
                }
                order_.push_back(key);
                return res;
            }
        }
        data_.push_back(std::make_pair(key, e));
        order_.push_back(key);
        while (static_cast<int>(data_.size()) > capacity_) {
            std::string oldest = order_.front();
            order_.erase(order_.begin());
            for (size_t i = 0; i < data_.size(); ++i) {
                if (data_[i].first == oldest) {
                    data_.erase(data_.begin() + i);
                    break;
                }
            }
        }
    }
    return res;
}

void TextCache::clear() {
    data_.clear();
    order_.clear();
}

// ---------------------------------------------------------------- 上下文窗口

Window readWindow(const std::string& path, int centerLine, int before, int after,
                  const std::string* forced, const int64_t* maxBytes, TextCache* cache,
                  int maxLineDisplay) {
    Window w;
    w.path = path;
    if (before < 0) before = 0;
    if (after < 0) after = 0;
    if (centerLine < 1) centerLine = 1;

    TextCache local;
    TextCache& use = cache ? *cache : local;
    ReadResult rr = use.lines(path, forced, maxBytes);
    if (!rr.ok) {
        if (rr.errorKind == 1) w.error = i18n::tr("文件已不存在，无法预览");
        else if (rr.errorKind == 2) w.error = i18n::tr("没有权限读取该文件");
        else w.error = i18n::trf("读取失败：{0}", {rr.osError});
        return w;
    }

    const int total = static_cast<int>(rr.lines.size());
    w.encoding = rr.encoding;
    w.truncated = rr.truncated;
    w.totalLines = total;
    if (total == 0) {
        if (!rr.truncated) w.error = i18n::tr("文件为空");
        return w;
    }

    // first 用未夹取的 centerLine 计算——与 Python 现状一致（center 越界时窗口为空）
    w.firstLine = centerLine - before > 1 ? centerLine - before : 1;
    w.lastLine = centerLine + after < total ? centerLine + after : total;
    for (int no = w.firstLine; no <= w.lastLine; ++no) {
        const std::string& src = rr.lines[static_cast<size_t>(no - 1)];
        std::string text = src;
        if (maxLineDisplay > 0 && utf8Length(src) > static_cast<size_t>(maxLineDisplay)) {
            text = utf8Substr(src, 0, static_cast<size_t>(maxLineDisplay));
            text += i18n::trf("…[行已截断，共 {0} 字符]",
                              {fmtInt(static_cast<int64_t>(utf8Length(src)))});
        }
        w.lines.push_back(std::make_pair(no, text));
    }
    w.centerLine = centerLine < total ? centerLine : total;
    return w;
}

}  // namespace text
}  // namespace sf

// sf_json.cpp —— sf_json.h 的实现。
//
// 对齐目标：
//   dump  == Python json.dumps(obj, ensure_ascii=False, indent=2)   （逐字节）
//   parse ~= Python json.loads                                        （语义等价）
// 浮点走 CPython repr(float) 的最短往返规则；缩进/分隔符/转义见下面各函数的注释。
#include "sf_json.h"

#include "sf_util.h"  // utf8Append / utf8Next

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cerrno>
#include <limits>

namespace sf {
namespace json {
namespace {

// 递归深度上限：超过就报错，避免恶意嵌套输入把栈打爆
constexpr int kMaxDepth = 200;

const char kHexLower[] = "0123456789abcdef";

// ---------------------------------------------------------------- 数字

// CPython repr(float) 风格：最短往返、始终带小数点或指数。
// 例：10.0 -> "10.0"   0.1 -> "0.1"   1e15 -> "1000000000000000.0"
//     1e16 -> "1e+16"  1e-4 -> "0.0001"  1e-5 -> "1e-05"  48.8 -> "48.8"
// 不能直接用 %g：它按"当前精度"决定是否转指数（%.1g 把 1000000.0 写成 1e+06），
// 而 Python 只看小数点位置（decpt <= -4 或 decpt > 16 才用指数）。
std::string doubleToRepr(double v) {
    if (std::isnan(v)) return "NaN";
    if (std::isinf(v)) return v < 0 ? "-Infinity" : "Infinity";

    const bool neg = std::signbit(v) != 0;
    const double av = neg ? -v : v;
    if (av == 0.0) return neg ? "-0.0" : "0.0";  // -0.0 要保留符号

    // 1) 最短能原值往返的有效位数（strtod 依赖默认 C locale 的 '.'，本模块不改 locale）
    char buf[64];
    int prec = 17;
    for (int p = 1; p <= 17; ++p) {
        std::snprintf(buf, sizeof(buf), "%.*g", p, av);
        if (std::strtod(buf, nullptr) == av) {
            prec = p;
            break;
        }
    }
    std::snprintf(buf, sizeof(buf), "%.*g", prec, av);

    // 2) 拆成 尾数数字串 digits 与 小数点位置 decpt：值 = 0.<digits> * 10^decpt
    size_t k = 0;
    if (buf[k] == '-' || buf[k] == '+') ++k;
    std::string intpart;
    std::string frac;
    while (buf[k] != '\0' && buf[k] != '.' && buf[k] != 'e' && buf[k] != 'E') {
        intpart.push_back(buf[k]);
        ++k;
    }
    if (buf[k] == '.') {
        ++k;
        while (buf[k] != '\0' && buf[k] != 'e' && buf[k] != 'E') {
            frac.push_back(buf[k]);
            ++k;
        }
    }
    int exp10 = 0;
    if (buf[k] == 'e' || buf[k] == 'E') exp10 = std::atoi(buf + k + 1);

    std::string digits = intpart + frac;
    int decpt = static_cast<int>(intpart.size()) + exp10;
    size_t first = digits.find_first_not_of('0');
    if (first == std::string::npos) return neg ? "-0.0" : "0.0";
    digits.erase(0, first);
    decpt -= static_cast<int>(first);
    while (digits.size() > 1 && digits.back() == '0') digits.pop_back();  // %g 一般已去掉

    // 3) 按 CPython 的阈值决定指数/定点写法
    std::string body;
    if (decpt <= -4 || decpt > 16) {
        body = digits.substr(0, 1);
        if (digits.size() > 1) {
            body.push_back('.');
            body += digits.substr(1);
        }
        const int e = decpt - 1;
        char eb[16];
        std::snprintf(eb, sizeof(eb), "%c%02d", e < 0 ? '-' : '+', e < 0 ? -e : e);
        body.push_back('e');
        body += eb;  // 指数至少两位：1e+16 / 1e-05 / 1.5e-300
    } else if (decpt <= 0) {
        body = "0.";
        body.append(static_cast<size_t>(-decpt), '0');
        body += digits;
    } else if (decpt >= static_cast<int>(digits.size())) {
        body = digits;
        body.append(static_cast<size_t>(decpt - static_cast<int>(digits.size())), '0');
        body += ".0";
    } else {
        body = digits.substr(0, static_cast<size_t>(decpt));
        body.push_back('.');
        body += digits.substr(static_cast<size_t>(decpt));
    }
    if (neg) body.insert(body.begin(), '-');
    return body;
}

// ---------------------------------------------------------------- 字符串转义

// ensure_ascii=False：只转义 " \ 与 <0x20；其余字节（含 >=0x7F、非法 UTF-8）原样输出。
// 0x7F（DEL）Python 也不转义，所以这里同样原样。
void escapeInto(const std::string& s, std::string& out) {
    out.push_back('"');
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b";  break;
            case '\f': out += "\\f";  break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:
                if (c < 0x20) {
                    out += "\\u00";
                    out.push_back(kHexLower[(c >> 4) & 0xF]);
                    out.push_back(kHexLower[c & 0xF]);  // \u00XX，十六进制小写
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
}

// ---------------------------------------------------------------- 写出

void indentInto(std::string& out, int spaces) {
    if (spaces > 0) out.append(static_cast<size_t>(spaces), ' ');
}

void dumpInto(const Ptr& v, int indent, int level, std::string& out);

// indent<0 的紧凑模式：分隔符是 "," 与 ":"，完全不插空白
void dumpCompact(const Ptr& v, std::string& out) {
    switch (v->kind) {
        case Kind::Array:
            out.push_back('[');
            for (size_t k = 0; k < v->items.size(); ++k) {
                if (k) out.push_back(',');
                dumpCompact(v->items[k], out);
            }
            out.push_back(']');
            break;
        case Kind::Object:
            out.push_back('{');
            for (size_t k = 0; k < v->members.size(); ++k) {
                if (k) out.push_back(',');
                escapeInto(v->members[k].first, out);
                out.push_back(':');
                dumpCompact(v->members[k].second, out);
            }
            out.push_back('}');
            break;
        default:
            dumpInto(v, -1, 0, out);
            break;
    }
}

// indent>=2 的美化模式：空对象 {} / 空数组 [] 不展开成两行（与 Python 一致）
void dumpPretty(const Ptr& v, int indent, int level, std::string& out) {
    const int inner = (level + 1) * indent;
    if (v->kind == Kind::Array) {
        if (v->items.empty()) {
            out += "[]";
            return;
        }
        out.push_back('[');
        for (size_t k = 0; k < v->items.size(); ++k) {
            if (k) out.push_back(',');
            out.push_back('\n');
            indentInto(out, inner);
            dumpInto(v->items[k], indent, level + 1, out);
        }
        out.push_back('\n');
        indentInto(out, level * indent);
        out.push_back(']');
        return;
    }
    if (v->members.empty()) {
        out += "{}";
        return;
    }
    out.push_back('{');
    for (size_t k = 0; k < v->members.size(); ++k) {
        if (k) out.push_back(',');
        out.push_back('\n');
        indentInto(out, inner);
        escapeInto(v->members[k].first, out);
        out += ": ";  // 键值分隔符
        dumpInto(v->members[k].second, indent, level + 1, out);
    }
    out.push_back('\n');
    indentInto(out, level * indent);
    out.push_back('}');
}

void dumpInto(const Ptr& v, int indent, int level, std::string& out) {
    if (!v || v->kind == Kind::Null) {
        out += "null";
        return;
    }
    switch (v->kind) {
        case Kind::Bool:   out += v->boolean ? "true" : "false"; break;
        case Kind::Int:    out += std::to_string(v->i); break;
        case Kind::Double: out += doubleToRepr(v->d); break;
        case Kind::String: escapeInto(v->s, out); break;
        case Kind::Array:
        case Kind::Object:
            if (indent < 0) dumpCompact(v, out);
            else dumpPretty(v, indent, level, out);
            break;
        default: out += "null"; break;
    }
}

}  // namespace

// ---------------------------------------------------------------- Value

Ptr Value::makeNull() { return std::make_shared<Value>(); }
Ptr Value::makeBool(bool v) {
    Ptr p = std::make_shared<Value>();
    p->kind = Kind::Bool;
    p->boolean = v;
    return p;
}
Ptr Value::makeInt(int64_t v) {
    Ptr p = std::make_shared<Value>();
    p->kind = Kind::Int;
    p->i = v;
    return p;
}
Ptr Value::makeDouble(double v) {
    Ptr p = std::make_shared<Value>();
    p->kind = Kind::Double;
    p->d = v;
    return p;
}
Ptr Value::makeString(const std::string& v) {
    Ptr p = std::make_shared<Value>();
    p->kind = Kind::String;
    p->s = v;
    return p;
}
Ptr Value::makeArray() {
    Ptr p = std::make_shared<Value>();
    p->kind = Kind::Array;
    return p;
}
Ptr Value::makeObject() {
    Ptr p = std::make_shared<Value>();
    p->kind = Kind::Object;
    return p;
}

Ptr Value::get(const std::string& key) const {
    for (const auto& kv : members) {
        if (kv.first == key) return kv.second;
    }
    return nullptr;
}

bool Value::has(const std::string& key) const { return get(key) != nullptr; }

size_t Value::size() const {
    switch (kind) {
        case Kind::Array:  return items.size();
        case Kind::Object: return members.size();
        case Kind::String: return s.size();
        default:           return 0;
    }
}

void Value::pushBack(const Ptr& v) {
    if (kind == Kind::Null) kind = Kind::Array;
    items.push_back(v ? v : makeNull());
}

void Value::set(const std::string& key, const Ptr& v) {
    if (kind == Kind::Null) kind = Kind::Object;
    for (auto& kv : members) {
        if (kv.first == key) {  // 重复键：只换值，位置保持首次出现（Python dict 语义）
            kv.second = v ? v : makeNull();
            return;
        }
    }
    members.emplace_back(key, v ? v : makeNull());
}

// ---------------------------------------------------------------- 解析器

namespace {

// 递归下降。nullptr 一律表示"出错"（JSON 的 null 是真实的 Value，所以不冲突）。
class Parser {
  public:
    // 存副本：报错误位置时要按码点数算行列，sf::utf8Next 需要可写引用；配置/CLI 的 JSON 很小。
    explicit Parser(const std::string& text) : text_(text) {}

    Ptr run(std::string& error) {
        error_.clear();
        Ptr v = value(0);
        if (!v) {
            error = error_;
            return nullptr;
        }
        skipWs();
        if (pos_ != text_.size()) {  // 尾部多余内容必须报错（Python json.loads 的行为）
            fail("Extra data");
            error = error_;
            return nullptr;
        }
        error.clear();
        return v;
    }

  private:
    std::string text_;
    size_t pos_ = 0;
    std::string error_;

    bool isTail() const { return pos_ >= text_.size(); }
    char peek() const { return text_[pos_]; }

    // Python 的 json 只承认 " \t \n \r" 四个空白字符，别的（NBSP 等）一律非法
    void skipWs() {
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r') break;
            ++pos_;
        }
    }

    // 错误消息带 Python 风格的 "line/column/char" 位置；char 按码点数（与 Python 一致）
    bool fail(const char* what) {
        if (error_.empty()) {  // 只保留最早的那个错误
            size_t line = 1, col = 1, cp = 0, i = 0;
            while (i < pos_ && i < text_.size()) {
                const size_t prev = i;
                const char c = text_[prev];
                utf8Next(text_, i);
                if (i <= prev) i = prev + 1;
                if (c == '\n') {
                    ++line;
                    col = 1;
                } else {
                    ++col;
                }
                ++cp;
            }
            char buf[160];
            std::snprintf(buf, sizeof(buf), "%s: line %u column %u (char %u)", what,
                          static_cast<unsigned>(line), static_cast<unsigned>(col),
                          static_cast<unsigned>(cp));
            error_ = buf;
        }
        return false;
    }

    static bool isDigit(char c) { return c >= '0' && c <= '9'; }

    bool literalIs(const char* word) {
        const size_t n = std::strlen(word);
        if (text_.size() - pos_ < n) return false;
        if (std::memcmp(text_.data() + pos_, word, n) != 0) return false;
        pos_ += n;
        return true;
    }

    // pos_ 指向起始的 '"'；out 里是原始 UTF-8 字节（非法 UTF-8 原样保留）
    bool stringLiteral(std::string& out) {
        ++pos_;
        for (;;) {
            if (isTail()) return fail("Unterminated string starting at");
            const unsigned char c = static_cast<unsigned char>(text_[pos_]);
            if (c == '"') {
                ++pos_;
                return true;
            }
            if (c == '\\') {
                ++pos_;
                if (isTail()) return fail("Unterminated string starting at");
                const char e = text_[pos_++];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!hex4(cp)) {
                            --pos_;
                            return fail("Invalid \\uXXXX escape");
                        }
                        if (cp >= 0xD800 && cp <= 0xDBFF && pos_ + 1 < text_.size() &&
                            text_[pos_] == '\\' && text_[pos_ + 1] == 'u') {
                            const size_t save = pos_;
                            pos_ += 2;
                            uint32_t lo = 0;
                            if (hex4(lo) && lo >= 0xDC00 && lo <= 0xDFFF) {
                                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                            } else {
                                pos_ = save;  // 落单的高位代理：按码点原样编码
                            }
                        }
                        utf8Append(out, cp);  // 代理区码点会编成 3 字节 CESU-8（见报告）
                        break;
                    }
                    default:
                        --pos_;
                        return fail("Invalid \\escape");
                }
                continue;
            }
            if (c < 0x20) return fail("Invalid control character at");  // 裸控制字符非法
            out.push_back(static_cast<char>(c));
            ++pos_;
        }
    }

    bool hex4(uint32_t& out) {
        if (pos_ + 4 > text_.size()) return false;
        uint32_t v = 0;
        for (int k = 0; k < 4; ++k) {
            const char c = text_[pos_ + k];
            uint32_t d;
            if (c >= '0' && c <= '9') d = static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') d = static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') d = static_cast<uint32_t>(c - 'A' + 10);
            else return false;
            v = (v << 4) | d;
        }
        pos_ += 4;
        out = v;
        return true;
    }

    // 含小数点/指数的一律保持 Double（哪怕 10.0），纯整数写 Kind::Int
    Ptr number() {
        const size_t start = pos_;
        if (peek() == '-') ++pos_;
        if (isTail()) return failValue();
        if (peek() == '0') {
            ++pos_;
        } else if (isDigit(peek())) {
            while (!isTail() && isDigit(peek())) ++pos_;
        } else {
            return failValue();
        }
        bool isInt = true;
        if (!isTail() && peek() == '.') {
            ++pos_;
            if (isTail() || !isDigit(peek())) return failPtr("Expecting digit");
            while (!isTail() && isDigit(peek())) ++pos_;
            isInt = false;
        }
        if (!isTail() && (peek() == 'e' || peek() == 'E')) {
            ++pos_;
            if (!isTail() && (peek() == '+' || peek() == '-')) ++pos_;
            if (isTail() || !isDigit(peek())) return failPtr("Invalid number");
            while (!isTail() && isDigit(peek())) ++pos_;
            isInt = false;
        }
        const std::string lexeme = text_.substr(start, pos_ - start);
        if (isInt) {
            errno = 0;
            char* end = nullptr;
            const long long v = std::strtoll(lexeme.c_str(), &end, 10);
            if (errno == ERANGE) {  // 超出 int64：Python 用任意精度整数，这里退化成 Double
                return Value::makeDouble(std::strtod(lexeme.c_str(), nullptr));
            }
            return Value::makeInt(static_cast<int64_t>(v));
        }
        return Value::makeDouble(std::strtod(lexeme.c_str(), nullptr));
    }

    Ptr failValue() {
        fail("Expecting value");
        return nullptr;
    }

    Ptr failPtr(const char* what) {
        fail(what);
        return nullptr;
    }

    Ptr object(int depth) {
        // depth = 已打开的容器层数；最多 200 层嵌套，避免恶意输入把栈打爆
        if (depth + 1 > kMaxDepth) return failPtr("Maximum nesting depth exceeded");
        const Ptr obj = Value::makeObject();
        ++pos_;  // '{'
        skipWs();
        if (!isTail() && peek() == '}') {
            ++pos_;
            return obj;
        }
        for (;;) {
            skipWs();
            if (isTail() || peek() != '"') {
                fail("Expecting property name enclosed in double quotes");
                return nullptr;
            }
            std::string key;
            if (!stringLiteral(key)) return nullptr;
            skipWs();
            if (isTail() || peek() != ':') {
                fail("Expecting ':' delimiter");
                return nullptr;
            }
            ++pos_;
            const Ptr item = value(depth + 1);
            if (!item) return nullptr;
            obj->set(key, item);
            skipWs();
            if (isTail()) return failPtr("Expecting ',' delimiter");
            if (peek() == ',') {
                ++pos_;
                continue;
            }
            if (peek() == '}') {
                ++pos_;
                return obj;
            }
            return failPtr("Expecting ',' delimiter");
        }
    }

    Ptr array(int depth) {
        if (depth + 1 > kMaxDepth) return failPtr("Maximum nesting depth exceeded");
        const Ptr arr = Value::makeArray();
        ++pos_;  // '['
        skipWs();
        if (!isTail() && peek() == ']') {
            ++pos_;
            return arr;
        }
        for (;;) {
            const Ptr item = value(depth + 1);
            if (!item) return nullptr;
            arr->pushBack(item);
            skipWs();
            if (isTail()) return failPtr("Expecting ',' delimiter");
            if (peek() == ',') {
                ++pos_;
                continue;
            }
            if (peek() == ']') {
                ++pos_;
                return arr;
            }
            return failPtr("Expecting ',' delimiter");
        }
    }

    Ptr value(int depth) {
        skipWs();
        if (isTail()) return failValue();
        const char c = peek();
        if (c == '{') return object(depth);
        if (c == '[') return array(depth);
        if (c == '"') {
            std::string s;
            if (!stringLiteral(s)) return nullptr;
            return Value::makeString(s);
        }
        if (c == 't') return literalIs("true") ? Value::makeBool(true) : failValue();
        if (c == 'f') return literalIs("false") ? Value::makeBool(false) : failValue();
        if (c == 'n') return literalIs("null") ? Value::makeNull() : failValue();
        // Python 的 json.loads 额外接受 NaN / Infinity / -Infinity（parse_constant）
        if (c == 'N') {
            if (literalIs("NaN")) {
                return Value::makeDouble(std::numeric_limits<double>::quiet_NaN());
            }
            return failValue();
        }
        if (c == 'I') {
            if (literalIs("Infinity")) {
                return Value::makeDouble(std::numeric_limits<double>::infinity());
            }
            return failValue();
        }
        if (c == '-' && text_.size() - pos_ >= 9 &&
            std::memcmp(text_.data() + pos_, "-Infinity", 9) == 0) {
            pos_ += 9;
            return Value::makeDouble(-std::numeric_limits<double>::infinity());
        }
        if (c == '-' || isDigit(c)) return number();
        return failValue();
    }
};

}  // namespace

Ptr parse(const std::string& text, std::string& error) {
    Parser p(text);
    return p.run(error);
}

std::string dump(const Ptr& v, int indent) {
    std::string out;
    dumpInto(v, indent, 0, out);
    return out;
}

std::string dumpWithTrailingNewline(const Ptr& v, int indent) {
    std::string out = dump(v, indent);
    out.push_back('\n');
    return out;
}

}  // namespace json
}  // namespace sf

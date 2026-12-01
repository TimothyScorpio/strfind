// sf_regex.cpp —— 正则解析（AST）→ 字节码 → 显式回溯虚拟机。见 sf_regex.h。
//
// 语法覆盖（Python re 的常用子集）：
//   . ^ $ \A \Z \b \B  [] 范围/取反/嵌套类别  () (?:) (?P<>) (?=) (?!) (?<=) (?<!) (?#) (?aiLmsux)
//   * + ? {m} {m,} {m,n} 及其惰性 ? 形式  |  \1..\99 反向引用
//   \d \D \w \W \s \S（内置 Unicode 表）\n \r \t \f \v \a \e \0 \xHH \uHHHH \UHHHHHHHH
//   未识别的转义按 Python 一样报错，非法量词/未闭合括号给出中文说明。
#include "sf_regex.h"

#include <string.h>

#include "sf_util.h"

namespace sf {
namespace {

const char32_t kBackslash = 92;   // 反斜杠：源码里不写字面量，避免转义层层叠加
const char32_t kLineFeed = 10;
const char32_t kCarriage = 13;
const char32_t kTab = 9;

constexpr int kMaxGroups = 32;
constexpr int kMaxRepeat = 1000;
constexpr int kMaxNodes = 30000;
constexpr int kMaxDepth = 200;
constexpr int kMaxClasses = 512;

// ---------------------------------------------------------------- AST

struct Ast {
    enum Op {
        Empty, Char, Any, Class, Concat, Alt, Repeat, Group, Backref, LookAhead, LookBack, Assert
    };
    Op op = Empty;
    uint32_t cp = 0;
    int cls = -1;
    int min = 0, max = -1;   // Repeat（max=-1 表示无限）
    int width = -1;          // LookBack 的定宽
    int anchor = 0;          // 0:^ 1:$ 2:\A 3:\Z 4:\b 5:\B
    int slot = -1;
    int ref = -1;
    bool greedy = true;
    bool positive = true;
    bool fold = false;
    bool dotAll = false;
    bool multiline = false;
    std::vector<int> kids;
};

struct Flags {
    bool i = false, s = false, m = false, x = false, a = false;
};

bool isFlagLetter(char32_t c) {
    return c == 'a' || c == 'i' || c == 'L' || c == 'm' || c == 's' || c == 'u' || c == 'x';
}

// 子表达式是否能匹配空串（用于把 ``(|)*`` 这类会死循环的重复收敛成一次，与 Python 行为一致）
bool canMatchEmpty(const std::vector<Ast>& n, int idx) {
    const Ast& a = n[idx];
    switch (a.op) {
        case Ast::Empty:
        case Ast::Assert:
        case Ast::LookAhead:
        case Ast::LookBack:
            return true;
        case Ast::Char:
        case Ast::Any:
        case Ast::Class:
        case Ast::Backref:
            return false;
        case Ast::Concat: {
            for (int k : a.kids)
                if (!canMatchEmpty(n, k)) return false;
            return true;
        }
        case Ast::Alt: {
            for (int k : a.kids)
                if (canMatchEmpty(n, k)) return true;
            return false;
        }
        case Ast::Group:
            return a.kids.empty() ? true : canMatchEmpty(n, a.kids[0]);
        case Ast::Repeat:
            if (a.min == 0) return true;
            return !a.kids.empty() && canMatchEmpty(n, a.kids[0]);
    }
    return false;
}

// 定宽计算：返回 -1 表示不定宽（Python 的 lookbehind 要求定宽）
int nodeWidth(const std::vector<Ast>& n, int idx) {
    const Ast& a = n[idx];
    switch (a.op) {
        case Ast::Empty:
        case Ast::Assert:
        case Ast::LookAhead:
        case Ast::LookBack:
            return 0;
        case Ast::Char:
        case Ast::Any:
        case Ast::Class:
            return 1;
        case Ast::Backref:
            return -1;
        case Ast::Concat: {
            int total = 0;
            for (int k : a.kids) {
                int w = nodeWidth(n, k);
                if (w < 0) return -1;
                total += w;
            }
            return total;
        }
        case Ast::Alt: {
            int first = -1;
            for (int k : a.kids) {
                int w = nodeWidth(n, k);
                if (w < 0) return -1;
                if (first < 0) first = w;
                else if (first != w) return -1;
            }
            return first < 0 ? 0 : first;
        }
        case Ast::Group:
            return a.kids.empty() ? 0 : nodeWidth(n, a.kids[0]);
        case Ast::Repeat: {
            if (a.kids.empty()) return 0;
            int w = nodeWidth(n, a.kids[0]);
            if (w < 0) return -1;
            if (a.min == a.max) return w * a.min;
            if (w == 0) return 0;
            return -1;
        }
    }
    return -1;
}

// ---------------------------------------------------------------- 解析器

class Parser {
  public:
    Parser(Matcher::Plan& plan, const std::u32string& pat, bool ignoreCase)
        : plan_(plan), pat_(pat) {
        base_.i = ignoreCase;
    }

    // 解析整条模式（顶层是一条 alternation）
    bool run() {
        int root = parseAlternation(base_, 0);
        if (root < 0) return false;
        if (pos_ != pat_.size()) {
            error_ = "未闭合的括号或多余字符";
            return false;
        }
        for (int r : backrefs_) {
            if (r < 1 || r > groupCount_) {
                error_ = "反向引用了不存在的分组";
                return false;
            }
        }
        root_ = root;
        groupCountOut_ = groupCount_;
        hasBackrefOut_ = !backrefs_.empty();
        return true;
    }

    int root() const { return root_; }
    const std::vector<Ast>& ast() const { return nodes_; }
    int groupCount() const { return groupCountOut_; }
    bool hasBackref() const { return hasBackrefOut_; }
    const std::string& error() const { return error_; }

  private:
    char32_t peek(size_t off = 0) const {
        return pos_ + off < pat_.size() ? pat_[pos_ + off] : 0;
    }
    int newAst(Ast::Op op) {
        if (static_cast<int>(nodes_.size()) >= kMaxNodes) {
            error_ = "模式过于复杂";
            return -1;
        }
        Ast a;
        a.op = op;
        nodes_.push_back(a);
        return static_cast<int>(nodes_.size()) - 1;
    }
    void fail(const char* msg) {
        if (error_.empty()) error_ = msg;
    }

    bool isHex(char32_t c) const {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    }
    int hexVal(char32_t c) const {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        return c - 'A' + 10;
    }
    bool readHex(int need, uint32_t& out) {
        if (pos_ + static_cast<size_t>(need) > pat_.size()) return false;
        uint32_t v = 0;
        for (int k = 0; k < need; ++k) {
            if (!isHex(pat_[pos_ + k])) return false;
            v = v * 16 + static_cast<uint32_t>(hexVal(pat_[pos_ + k]));
        }
        pos_ += need;
        out = v;
        return true;
    }

    int addClass(const Matcher::ClassDef& def) {
        if (static_cast<int>(plan_.classes.size()) >= kMaxClasses) {
            fail("字符类过多");
            return -1;
        }
        plan_.classes.push_back(def);
        return static_cast<int>(plan_.classes.size()) - 1;
    }

    bool applyFlags(const std::u32string& spec, Flags& f) const {
        bool negate = false;
        for (size_t i = 0; i < spec.size(); ++i) {
            char32_t c = spec[i];
            if (c == '-') {
                negate = true;
                continue;
            }
            bool set = !negate;
            switch (c) {
                case 'i': f.i = set; break;
                case 's': f.s = set; break;
                case 'm': f.m = set; break;
                case 'x': f.x = set; break;
                case 'a': f.a = set; break;
                case 'u': case 'L': break;  // Python 里是默认值 / locale，无实际效果
                default: return false;
            }
        }
        return true;
    }

    int parseAlternation(Flags f, int depth) {
        if (depth > kMaxDepth) {
            fail("模式嵌套过深");
            return -1;
        }
        int first = parseSequence(f, depth + 1);
        if (first < 0) return -1;
        std::vector<int> branches;
        branches.push_back(first);
        while (peek() == '|') {
            ++pos_;
            int b = parseSequence(f, depth + 1);
            if (b < 0) return -1;
            branches.push_back(b);
        }
        if (branches.size() == 1) return branches[0];
        int n = newAst(Ast::Alt);
        if (n < 0) return -1;
        nodes_[n].kids = branches;
        return n;
    }

    int parseSequence(Flags f, int depth) {
        std::vector<int> items;
        for (;;) {
            char32_t c = peek();
            if (c == 0 || c == '|' || c == ')') break;
            if (f.x) {
                if (c == ' ' || (c >= 9 && c <= 13)) {
                    ++pos_;
                    continue;
                }
                if (c == '#') {
                    while (pos_ < pat_.size() && pat_[pos_] != kLineFeed) ++pos_;
                    continue;
                }
            }
            // 内联标志 (?aiLmsux)：只影响本组剩余部分
            if (c == '(' && peek(1) == '?') {
                size_t j = pos_ + 2;
                bool okFlags = true;
                while (j < pat_.size() && pat_[j] != ')' && pat_[j] != ':') {
                    if (!isFlagLetter(pat_[j]) && pat_[j] != '-') {
                        okFlags = false;
                        break;
                    }
                    ++j;
                }
                if (okFlags && j < pat_.size() && pat_[j] == ')' && j > pos_ + 2) {
                    Flags nf = f;
                    if (!applyFlags(pat_.substr(pos_ + 2, j - pos_ - 2), nf)) {
                        fail("内联标志不支持");
                        return -1;
                    }
                    f = nf;
                    pos_ = j + 1;
                    continue;
                }
            }
            int atom = parseAtom(f, depth + 1);
            if (atom < 0) return -1;
            int min = 0, max = -1;
            bool greedy = true;
            int q = parseQuantifier(min, max, greedy);
            if (q < 0) return -1;
            if (q > 0) {
                int rep = newAst(Ast::Repeat);
                if (rep < 0) return -1;
                nodes_[rep].min = min;
                nodes_[rep].max = max;
                nodes_[rep].greedy = greedy;
                nodes_[rep].kids.push_back(atom);
                atom = rep;
            }
            items.push_back(atom);
        }
        if (items.empty()) return newAst(Ast::Empty);
        if (items.size() == 1) return items[0];
        int n = newAst(Ast::Concat);
        if (n < 0) return -1;
        nodes_[n].kids = items;
        return n;
    }

    // 返回 1=找到量词 0=没有 -1=出错
    int parseQuantifier(int& minOut, int& maxOut, bool& greedyOut) {
        char32_t c = peek();
        int min = 0, max = -1;
        if (c == '*') {
            min = 0;
            max = -1;
            ++pos_;
        } else if (c == '+') {
            min = 1;
            max = -1;
            ++pos_;
        } else if (c == '?') {
            min = 0;
            max = 1;
            ++pos_;
        } else if (c == '{') {
            size_t save = pos_;
            size_t j = pos_ + 1;
            size_t ds = j;
            while (j < pat_.size() && pat_[j] >= '0' && pat_[j] <= '9') ++j;
            if (j == ds) return 0;  // 不是合法量词，按字面量 '{' 处理（与 Python 一致）
            int mn = 0;
            for (; ds < j; ++ds) mn = mn * 10 + (pat_[ds] - '0');
            int mx = mn;
            if (j < pat_.size() && pat_[j] == ',') {
                ++j;
                size_t ds2 = j;
                while (j < pat_.size() && pat_[j] >= '0' && pat_[j] <= '9') ++j;
                if (j == ds2)
                    mx = -1;
                else {
                    mx = 0;
                    for (size_t k = ds2; k < j; ++k) mx = mx * 10 + (pat_[k] - '0');
                }
            }
            if (j >= pat_.size() || pat_[j] != '}') {
                pos_ = save;
                return 0;
            }
            pos_ = j + 1;
            if (mx >= 0 && mx < mn) {
                fail("重复次数下限大于上限");
                return -1;
            }
            if (mn > kMaxRepeat || mx > kMaxRepeat) {
                fail("重复次数过大");
                return -1;
            }
            min = mn;
            max = mx;
        } else {
            return 0;
        }
        bool greedy = true;
        if (peek() == '?') {
            greedy = false;
            ++pos_;
        } else if (peek() == '+') {
            fail("不支持 possessive 量词");
            return -1;
        }
        minOut = min;
        maxOut = max;
        greedyOut = greedy;
        return 1;
    }

    int parseAtom(Flags f, int depth) {
        char32_t c = peek();
        if (c == '(') return parseGroup(f, depth);
        if (c == '[') {
            int cls = parseClass(f);
            if (cls < 0) return -1;
            int n = newAst(Ast::Class);
            if (n < 0) return -1;
            nodes_[n].cls = cls;
            return n;
        }
        if (c == '.') {
            ++pos_;
            int n = newAst(Ast::Any);
            if (n < 0) return -1;
            nodes_[n].dotAll = f.s;
            return n;
        }
        if (c == '^') {
            ++pos_;
            int n = newAst(Ast::Assert);
            if (n < 0) return -1;
            nodes_[n].anchor = 0;
            nodes_[n].multiline = f.m;
            return n;
        }
        if (c == '$') {
            ++pos_;
            int n = newAst(Ast::Assert);
            if (n < 0) return -1;
            nodes_[n].anchor = 1;
            nodes_[n].multiline = f.m;
            return n;
        }
        if (c == '*' || c == '+' || c == '?') {
            fail("重复修饰符前面必须有内容");
            return -1;
        }
        if (c == kBackslash) return parseEscape(f);
        int n = newAst(Ast::Char);
        if (n < 0) return -1;
        nodes_[n].cp = pat_[pos_];
        nodes_[n].fold = f.i;
        ++pos_;
        return n;
    }

    // 字符类里的一个"元素"：普通码点或 \d \w \s 这类类别
    struct ClassItem {
        bool ok = false;
        bool isClass = false;
        int cpClass = 0;
        bool neg = false;
        uint32_t cp = 0;
    };

    ClassItem readClassAtom() {
        ClassItem it;
        char32_t c = peek();
        if (c == kBackslash) {
            if (pos_ + 1 >= pat_.size()) {
                fail("正则表达式以反斜杠结尾");
                return it;
            }
            char32_t e = pat_[pos_ + 1];
            if (e == 'd' || e == 'D' || e == 'w' || e == 'W' || e == 's' || e == 'S') {
                it.ok = true;
                it.isClass = true;
                it.cpClass = (e == 'd' || e == 'D') ? 1 : ((e == 'w' || e == 'W') ? 2 : 3);
                it.neg = (e == 'D' || e == 'W' || e == 'S');
                pos_ += 2;
                return it;
            }
            if (e == 'b') {  // 类内 \b 是退格符（Python 同）
                it.ok = true;
                it.cp = 8;
                pos_ += 2;
                return it;
            }
            uint32_t cp = 0;
            if (simpleEscape(e, cp)) {
                it.ok = true;
                it.cp = cp;
                pos_ += 2;
                return it;
            }
            if (e == 'x') {
                pos_ += 2;
                if (!readHex(2, cp)) {
                    fail("\\x 需要两位十六进制");
                    return it;
                }
                it.ok = true;
                it.cp = cp;
                return it;
            }
            if (e == 'u') {
                pos_ += 2;
                if (!readHex(4, cp)) {
                    fail("\\u 需要四位十六进制");
                    return it;
                }
                it.ok = true;
                it.cp = cp;
                return it;
            }
            if (e == 'U') {
                pos_ += 2;
                if (!readHex(8, cp)) {
                    fail("\\U 需要八位十六进制");
                    return it;
                }
                it.ok = true;
                it.cp = cp;
                return it;
            }
            if (e >= '0' && e <= '7') {  // 八进制
                pos_ += 1;
                int v = 0, cnt = 0;
                while (cnt < 3 && pos_ < pat_.size() && pat_[pos_] >= '0' && pat_[pos_] <= '7') {
                    v = v * 8 + (pat_[pos_] - '0');
                    ++pos_;
                    ++cnt;
                }
                it.ok = true;
                it.cp = static_cast<uint32_t>(v);
                return it;
            }
            if ((e >= 'a' && e <= 'z') || (e >= 'A' && e <= 'Z')) {
                fail("不支持的转义序列");
                return it;
            }
            it.ok = true;
            it.cp = e;
            pos_ += 2;
            return it;
        }
        if (c == 0) {
            fail("未闭合的字符类");
            return it;
        }
        it.ok = true;
        it.cp = c;
        ++pos_;
        return it;
    }

    int parseClass(Flags f) {
        ++pos_;  // '['
        Matcher::ClassDef def;
        def.fold = f.i;
        def.ascii = f.a;
        if (peek() == '^') {
            def.neg = true;
            ++pos_;
        }
        bool first = true;
        for (;;) {
            if (pos_ >= pat_.size()) {
                fail("未闭合的字符类");
                return -1;
            }
            if (peek() == ']' && !first) {
                ++pos_;
                break;
            }
            first = false;
            ClassItem lo = readClassAtom();
            if (!lo.ok) return -1;
            if (lo.isClass) {
                Matcher::ClassRange r;
                r.cpClass = lo.cpClass;
                r.neg = lo.neg;
                def.items.push_back(r);
                continue;
            }
            // 区间？"a-z" 里的 '-' 在末尾或紧跟 ']' 时按字面量
            if (peek() == '-' && pos_ + 1 < pat_.size() && pat_[pos_ + 1] != ']') {
                ++pos_;
                ClassItem hi = readClassAtom();
                if (!hi.ok) return -1;
                if (hi.isClass) {
                    fail("字符类区间右端不能是类别");
                    return -1;
                }
                if (hi.cp < lo.cp) {
                    fail("字符类区间左端大于右端");
                    return -1;
                }
                Matcher::ClassRange r;
                r.lo = lo.cp;
                r.hi = hi.cp;
                def.items.push_back(r);
            } else {
                Matcher::ClassRange r;
                r.lo = lo.cp;
                r.hi = lo.cp;
                def.items.push_back(r);
            }
        }
        if (def.items.empty()) {
            fail("字符类为空");
            return -1;
        }
        return addClass(def);
    }

    int parseGroup(Flags f, int depth) {
        ++pos_;  // '('
        int kind = 0;  // 0=捕获组 1=非捕获 2=(?= 3=(?! 4=(?<= 5=(?<!
        std::string name;
        Flags inner = f;
        if (peek() == '?') {
            ++pos_;
            char32_t c = peek();
            if (c == 'P') {
                ++pos_;
                if (peek() == '<') {
                    ++pos_;
                    while (pos_ < pat_.size() && pat_[pos_] != '>') {
                        name.push_back(static_cast<char>(pat_[pos_] < 0x80 ? pat_[pos_] : 0x3F));
                        ++pos_;
                    }
                    if (peek() != '>') {
                        fail("命名分组缺少 >");
                        return -1;
                    }
                    ++pos_;
                } else if (peek() == '=') {
                    ++pos_;
                    while (pos_ < pat_.size() && pat_[pos_] != ')') {
                        name.push_back(static_cast<char>(pat_[pos_] < 0x80 ? pat_[pos_] : 0x3F));
                        ++pos_;
                    }
                    if (peek() != ')') {
                        fail("反向引用缺少 )");
                        return -1;
                    }
                    ++pos_;
                    int slot = -1;
                    for (size_t k = 0; k < nameToSlot_.size(); ++k) {
                        if (nameToSlot_[k].first == name) {
                            slot = nameToSlot_[k].second;
                            break;
                        }
                    }
                    if (slot < 0) {
                        fail("引用了未定义的分组名");
                        return -1;
                    }
                    int n = newAst(Ast::Backref);
                    if (n < 0) return -1;
                    nodes_[n].ref = slot;
                    backrefs_.push_back(slot);
                    hasBackref_ = true;
                    return n;
                } else {
                    fail("不支持的 (?P 形式");
                    return -1;
                }
            } else if (c == '#') {
                while (pos_ < pat_.size() && pat_[pos_] != ')') ++pos_;
                if (peek() != ')') {
                    fail("(?# 注释缺少 )");
                    return -1;
                }
                ++pos_;
                return newAst(Ast::Empty);
            } else if (c == '=') {
                kind = 2;
                ++pos_;
            } else if (c == '!') {
                kind = 3;
                ++pos_;
            } else if (c == '<') {
                ++pos_;
                if (peek() == '=') {
                    kind = 4;
                    ++pos_;
                } else if (peek() == '!') {
                    kind = 5;
                    ++pos_;
                } else {
                    fail("不支持的 (?< 形式");
                    return -1;
                }
            } else if (c == ':') {
                kind = 1;
                ++pos_;
            } else if (isFlagLetter(c) || c == '-') {
                size_t j = pos_;
                while (j < pat_.size() && pat_[j] != ':' && pat_[j] != ')') ++j;
                if (j >= pat_.size() || pat_[j] != ':') {
                    fail("内联标志形式不支持");
                    return -1;
                }
                if (!applyFlags(pat_.substr(pos_, j - pos_), inner)) {
                    fail("内联标志不支持");
                    return -1;
                }
                pos_ = j + 1;
                kind = 1;
            } else {
                fail("不支持的分组语法");
                return -1;
            }
        }

        int body = parseAlternation(inner, depth + 1);
        if (body < 0) return -1;
        if (peek() != ')') {
            fail("未闭合的分组");
            return -1;
        }
        ++pos_;

        if (kind == 0) {
            if (groupCount_ >= kMaxGroups) {
                fail("分组数量过多");
                return -1;
            }
            int n = newAst(Ast::Group);
            if (n < 0) return -1;
            nodes_[n].slot = ++groupCount_;
            if (!name.empty()) nameToSlot_.push_back(std::make_pair(name, nodes_[n].slot));
            nodes_[n].kids.push_back(body);
            return n;
        }
        if (kind == 1) return body;  // 非捕获组直接用子表达式
        if (kind == 2 || kind == 3) {
            int n = newAst(Ast::LookAhead);
            if (n < 0) return -1;
            nodes_[n].positive = (kind == 2);
            nodes_[n].kids.push_back(body);
            return n;
        }
        int w = nodeWidth(nodes_, body);
        if (w < 0) {
            fail("lookbehind 要求定宽模式");
            return -1;
        }
        int n = newAst(Ast::LookBack);
        if (n < 0) return -1;
        nodes_[n].positive = (kind == 4);
        nodes_[n].width = w;
        nodes_[n].kids.push_back(body);
        return n;
    }

    // \n \r \t … 这类定长转义；返回 false 表示不是这类
    bool simpleEscape(char32_t e, uint32_t& cp) const {
        switch (e) {
            case 'n': cp = kLineFeed; return true;
            case 'r': cp = kCarriage; return true;
            case 't': cp = kTab; return true;
            case 'f': cp = 12; return true;
            case 'v': cp = 11; return true;
            case 'a': cp = 7; return true;
            case 'e': cp = 27; return true;
            default: return false;
        }
    }

    int parseEscape(Flags f) {
        if (pos_ + 1 >= pat_.size()) {
            fail("正则表达式以反斜杠结尾");
            return -1;
        }
        char32_t e = pat_[pos_ + 1];
        if (e == 'd' || e == 'D' || e == 'w' || e == 'W' || e == 's' || e == 'S') {
            Matcher::ClassDef def;
            def.fold = f.i;
            def.ascii = f.a;
            Matcher::ClassRange r;
            r.cpClass = (e == 'd' || e == 'D') ? 1 : ((e == 'w' || e == 'W') ? 2 : 3);
            r.neg = (e == 'D' || e == 'W' || e == 'S');
            def.items.push_back(r);
            int cls = addClass(def);
            if (cls < 0) return -1;
            pos_ += 2;
            int n = newAst(Ast::Class);
            if (n < 0) return -1;
            nodes_[n].cls = cls;
            return n;
        }
        if (e == 'b' || e == 'B' || e == 'A' || e == 'Z') {
            pos_ += 2;
            int n = newAst(Ast::Assert);
            if (n < 0) return -1;
            nodes_[n].anchor = (e == 'b') ? 4 : (e == 'B') ? 5 : (e == 'A') ? 2 : 3;
            nodes_[n].positive = (e == 'b' || e == 'A' || e == 'Z');
            return n;
        }
        uint32_t cp = 0;
        if (simpleEscape(e, cp)) {
            pos_ += 2;
            int n = newAst(Ast::Char);
            if (n < 0) return -1;
            nodes_[n].cp = cp;
            return n;
        }
        if (e == 'x' || e == 'u' || e == 'U') {
            int need = (e == 'x') ? 2 : (e == 'u') ? 4 : 8;
            pos_ += 2;
            if (!readHex(need, cp)) {
                fail("转义的十六进制位数不足");
                return -1;
            }
            int n = newAst(Ast::Char);
            if (n < 0) return -1;
            nodes_[n].cp = cp;
            return n;
        }
        if (e >= '1' && e <= '9') {
            pos_ += 1;                        // 现在 pos_ 指向第一位数字（不是反斜杠）
            int v = static_cast<int>(pat_[pos_] - '0');
            ++pos_;
            if (pos_ < pat_.size() && pat_[pos_] >= '0' && pat_[pos_] <= '9') {
                // Python 会先看分组是否存在；这里统一按"两位优先"，末尾再校验
                v = v * 10 + static_cast<int>(pat_[pos_] - '0');
                ++pos_;
            }
            int n = newAst(Ast::Backref);
            if (n < 0) return -1;
            nodes_[n].ref = v;
            backrefs_.push_back(v);
            hasBackref_ = true;
            return n;
        }
        if (e >= '0' && e <= '7') {
            pos_ += 1;
            int v = 0, cnt = 0;
            while (cnt < 3 && pos_ < pat_.size() && pat_[pos_] >= '0' && pat_[pos_] <= '7') {
                v = v * 8 + (pat_[pos_] - '0');
                ++pos_;
                ++cnt;
            }
            int n = newAst(Ast::Char);
            if (n < 0) return -1;
            nodes_[n].cp = static_cast<uint32_t>(v);
            return n;
        }
        if (e == 'N' || e == 'p' || e == 'P') {
            fail("不支持的转义序列");
            return -1;
        }
        if ((e >= 'a' && e <= 'z') || (e >= 'A' && e <= 'Z')) {
            fail("不支持的转义序列");
            return -1;
        }
        pos_ += 2;
        int n = newAst(Ast::Char);
        if (n < 0) return -1;
        nodes_[n].cp = e;
        return n;
    }

    Matcher::Plan& plan_;
    const std::u32string& pat_;
    size_t pos_ = 0;
    Flags base_;
    std::vector<Ast> nodes_;
    std::vector<std::pair<std::string, int>> nameToSlot_;
    std::vector<int> backrefs_;
    int groupCount_ = 0;
    bool hasBackref_ = false;
    int root_ = -1;
    int groupCountOut_ = 0;
    bool hasBackrefOut_ = false;
    std::string error_;
};

// ---------------------------------------------------------------- AST → 字节码

class Compiler {
  public:
    Compiler(const std::vector<Ast>& ast, Matcher::Plan& plan) : ast_(ast), plan_(plan) {}

    bool compile(int root) {
        emitNode(root);
        return error_.empty();
    }
    const std::string& error() const { return error_; }

  private:
    int here() const { return static_cast<int>(plan_.prog.size()); }
    int emit(const Matcher::Instr& in) {
        if (here() >= 400000) {
            fail("模式过于复杂");
            return -1;
        }
        plan_.prog.push_back(in);
        return here() - 1;
    }
    void fail(const char* msg) {
        if (error_.empty()) error_ = msg;
    }

    void emitNode(int n) {
        if (n < 0 || !error_.empty()) return;
        const Ast& a = ast_[n];
        switch (a.op) {
            case Ast::Empty:
                break;
            case Ast::Char: {
                Matcher::Instr in;
                in.op = Matcher::Instr::Char;
                in.a = a.cp;
                in.fold = a.fold;
                emit(in);
                break;
            }
            case Ast::Any: {
                Matcher::Instr in;
                in.op = Matcher::Instr::Any;
                in.a = a.dotAll ? 1 : 0;
                emit(in);
                break;
            }
            case Ast::Class: {
                Matcher::Instr in;
                in.op = Matcher::Instr::Class;
                in.b = a.cls;
                if (a.cls >= 0 && a.cls < static_cast<int>(plan_.classes.size())) {
                    const Matcher::ClassDef& cd = plan_.classes[a.cls];
                    in.a = (cd.fold ? 1u : 0u) | (cd.ascii ? 2u : 0u);
                }
                emit(in);
                break;
            }
            case Ast::Concat:
                for (int k : a.kids) emitNode(k);
                break;
            case Ast::Alt:
                emitAlt(a.kids);
                break;
            case Ast::Group: {
                if (plan_.hasBackref) {
                    Matcher::Instr in;
                    in.op = Matcher::Instr::Mark;
                    in.a = 0;
                    in.b = a.slot;
                    emit(in);
                }
                if (!a.kids.empty()) emitNode(a.kids[0]);
                if (plan_.hasBackref) {
                    Matcher::Instr in;
                    in.op = Matcher::Instr::Mark;
                    in.a = 1;  // 记录组的结束位置
                    in.b = a.slot;
                    emit(in);
                }
                break;
            }
            case Ast::Backref: {
                Matcher::Instr in;
                in.op = Matcher::Instr::Backref;
                in.b = a.ref;
                emit(in);
                break;
            }
            case Ast::Assert: {
                Matcher::Instr in;
                in.op = Matcher::Instr::Assert;
                in.a = static_cast<uint32_t>(a.anchor);
                in.fold = a.multiline;
                in.positive = a.positive;
                emit(in);
                break;
            }
            case Ast::LookAhead:
            case Ast::LookBack: {
                Matcher::Instr hole;
                hole.op = (a.op == Ast::LookAhead) ? Matcher::Instr::LookAhead
                                                   : Matcher::Instr::LookBack;
                hole.positive = a.positive;
                hole.a = static_cast<uint32_t>(a.op == Ast::LookBack ? a.width : 0);
                int pc = emit(hole);
                if (pc < 0) return;
                int body = here();
                if (!a.kids.empty()) emitNode(a.kids[0]);
                plan_.prog[pc].b = body;
                plan_.prog[pc].c = here();
                break;
            }
            case Ast::Repeat:
                emitRepeat(a);
                break;
        }
    }

    void emitAlt(const std::vector<int>& kids) {
        struct Piece {
            int split, body, jmp;
        };
        std::vector<Piece> pieces;
        for (size_t k = 0; k + 1 < kids.size(); ++k) {
            Matcher::Instr sp;
            sp.op = Matcher::Instr::Split;
            int spPc = emit(sp);
            int body = here();
            emitNode(kids[k]);
            Matcher::Instr j;
            j.op = Matcher::Instr::Jmp;
            int jmpPc = emit(j);
            pieces.push_back({spPc, body, jmpPc});
        }
        int lastStart = here();
        emitNode(kids.back());
        int end = here();
        for (size_t k = 0; k < pieces.size(); ++k) {
            if (pieces[k].split < 0) continue;
            plan_.prog[pieces[k].split].b = pieces[k].body;
            plan_.prog[pieces[k].split].c =
                (k + 1 < pieces.size()) ? pieces[k + 1].split : lastStart;
            if (pieces[k].jmp >= 0) plan_.prog[pieces[k].jmp].b = end;
        }
    }

    void emitRepeat(const Ast& a) {
        if (a.kids.empty()) return;
        int kid = a.kids[0];
        int lo = a.min, hi = a.max;
        // 体能匹配空串时，Python 也只会重复一次就停（否则会死循环），这里等价收敛
        if (canMatchEmpty(ast_, kid) && hi != lo) hi = lo + 1;
        for (int k = 0; k < lo; ++k) emitNode(kid);
        if (error_.empty() && hi < 0) {
            Matcher::Instr sp;
            sp.op = Matcher::Instr::Split;
            int spPc = emit(sp);
            int body = here();
            emitNode(kid);
            Matcher::Instr j;
            j.op = Matcher::Instr::Jmp;
            j.b = spPc;
            emit(j);
            int exitPc = here();
            if (spPc >= 0) {
                plan_.prog[spPc].b = a.greedy ? body : exitPc;
                plan_.prog[spPc].c = a.greedy ? exitPc : body;
            }
            return;
        }
        int extra = (hi < 0) ? 0 : hi - lo;
        if (extra <= 0) return;
        std::vector<std::pair<int, int>> opts;  // (split pc, body start)
        for (int k = 0; k < extra; ++k) {
            Matcher::Instr sp;
            sp.op = Matcher::Instr::Split;
            int spPc = emit(sp);
            int body = here();
            emitNode(kid);
            opts.push_back(std::make_pair(spPc, body));
        }
        int end = here();
        for (size_t k = 0; k < opts.size(); ++k) {
            if (opts[k].first < 0) continue;
            plan_.prog[opts[k].first].b = a.greedy ? opts[k].second : end;
            plan_.prog[opts[k].first].c = a.greedy ? end : opts[k].second;
        }
    }

    const std::vector<Ast>& ast_;
    Matcher::Plan& plan_;
    std::string error_;
};

}  // namespace

// ---------------------------------------------------------------- 匹配

namespace {
// 捕获槽范围：marks[slot] 存开始，marks[slot + kMarkSpan] 存结束
const int kMarkSpan = 33;
const int kMarkCount = 66;
}  // namespace

bool Matcher::isWordAt(const std::u32string& t, size_t i, size_t n) {
    return i < n && isWordCp(t[i]);
}

bool Matcher::charEqual(bool fold, uint32_t want, uint32_t got) const {
    if (!fold) return want == got;
    return cpToLower(want) == cpToLower(got);
}

bool Matcher::classMatches(int idx, uint32_t cp) const {
    if (idx < 0 || idx >= static_cast<int>(classes_.size())) return false;
    const ClassDef& def = classes_[idx];
    uint32_t variants[3];
    size_t vn = 1;
    variants[0] = cp;
    if (def.fold) {
        uint32_t lo = cpToLower(cp), up = cpToUpper(cp);
        if (lo != cp) variants[vn++] = lo;
        if (up != cp && up != lo) variants[vn++] = up;
    }
    bool in = false;
    for (size_t v = 0; v < vn && !in; ++v) {
        uint32_t c = variants[v];
        for (const ClassRange& r : def.items) {
            bool m;
            if (r.cpClass == 1)
                m = def.ascii ? (c >= '0' && c <= '9') : isDigitCp(c);
            else if (r.cpClass == 2)
                m = def.ascii ? ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                                 (c >= '0' && c <= '9') || c == '_')
                              : isWordCp(c);
            else if (r.cpClass == 3)
                m = def.ascii ? (c == ' ' || (c >= 9 && c <= 13)) : isSpaceCp(c);
            else
                m = (c >= r.lo && c <= r.hi);
            if (r.neg) m = !m;
            if (m) {
                in = true;
                break;
            }
        }
    }
    return def.neg ? !in : in;
}

bool Matcher::runRange(int lo, int hi, const std::u32string& text, size_t start, size_t mustEndAt,
                       bool checkEnd, size_t* outEnd, std::vector<Frame>& stack,
                       int32_t* marks) const {
    const size_t n = text.size();
    const int progLen = static_cast<int>(prog_.size());
    size_t pos = start;
    int pc = lo;
    for (;;) {
        bool ok = true;
        bool accepted = (pc >= hi) || (pc >= 0 && pc < progLen && prog_[pc].op == Instr::Match);
        if (!accepted) {
            if (pc < 0 || pc >= progLen) return false;
            const Instr& in = prog_[pc];
            switch (in.op) {
                case Instr::Char: {
                    if (pos >= n) {
                        ok = false;
                        break;
                    }
                    ok = charEqual(in.fold, in.a, text[pos]);
                    if (ok) ++pos;
                    break;
                }
                case Instr::Any: {
                    if (pos >= n) {
                        ok = false;
                        break;
                    }
                    if (in.a == 0 && text[pos] == 10) {
                        ok = false;
                        break;
                    }
                    ++pos;
                    break;
                }
                case Instr::Class: {
                    if (pos >= n) {
                        ok = false;
                        break;
                    }
                    ok = classMatches(in.b, text[pos]);
                    if (ok) ++pos;
                    break;
                }
                case Instr::Mark: {
                    // a==0 记开始、a==1 记结束。两支必须互斥：
                    // 之前无条件写 marks[b]，结束标记会把开始位置覆盖成同一个值，
                    // 反向引用于是匹配空串（(.)\1 变成每个字符都命中）。
                    if (marks && in.b >= 0 && in.b < kMarkSpan) {
                        if (in.a == 0) marks[in.b] = static_cast<int32_t>(pos);
                        else marks[kMarkSpan + in.b] = static_cast<int32_t>(pos);
                    }
                    break;
                }
                case Instr::Backref: {
                    if (!marks || in.b < 0 || in.b >= kMarkSpan) {
                        ok = false;
                        break;
                    }
                    int32_t gs = marks[in.b];
                    int32_t ge = marks[kMarkSpan + in.b];
                    if (gs < 0 || ge < gs) break;  // 组未参与匹配 → 匹配空串
                    size_t glen = static_cast<size_t>(ge - gs);
                    if (pos + glen > n) {
                        ok = false;
                        break;
                    }
                    for (size_t k = 0; k < glen; ++k) {
                        if (!charEqual(ignoreCase_, text[static_cast<size_t>(gs) + k],
                                       text[pos + k])) {
                            ok = false;
                            break;
                        }
                    }
                    if (ok) pos += glen;
                    break;
                }
                case Instr::Jmp: {
                    pc = in.b;
                    continue;
                }
                case Instr::Split: {
                    Frame fr;
                    fr.pc = in.c;
                    fr.pos = pos;
                    if (marks) memcpy(fr.marks, marks, sizeof(fr.marks));
                    stack.push_back(fr);
                    pc = in.b;
                    continue;
                }
                case Instr::Assert: {
                    switch (in.a) {
                        case 0:  // ^
                            ok = (pos == 0) || (in.fold && pos > 0 && text[pos - 1] == 10);
                            break;
                        case 1:  // $
                            ok = in.fold ? (pos == n || text[pos] == 10)
                                         : (pos == n || (pos + 1 == n && text[pos] == 10));
                            break;
                        case 2: ok = (pos == 0); break;  // \A
                        case 3: ok = (pos == n); break;  // \Z
                        case 4: {                        // \b
                            bool before = pos > 0 && isWordCp(text[pos - 1]);
                            bool after = pos < n && isWordCp(text[pos]);
                            ok = (before != after);
                            break;
                        }
                        case 5: {  // \B
                            bool before = pos > 0 && isWordCp(text[pos - 1]);
                            bool after = pos < n && isWordCp(text[pos]);
                            ok = (before == after);
                            break;
                        }
                        default: ok = false; break;
                    }
                    if (!in.positive) ok = !ok;
                    break;
                }
                case Instr::LookAhead:
                case Instr::LookBack: {
                    // lookaround 用独立的回溯栈与捕获副本（零宽，不改 pos）
                    std::vector<Frame> nested;
                    int32_t copy[kMarkCount];
                    int32_t* np = nullptr;
                    if (marks) {
                        memcpy(copy, marks, sizeof(copy));
                        np = copy;
                    }
                    size_t e = 0;
                    bool m = false;
                    if (in.op == Instr::LookAhead) {
                        m = runRange(in.b, in.c, text, pos, 0, false, &e, nested, np);
                    } else {
                        size_t w = in.a;
                        if (pos >= w)
                            m = runRange(in.b, in.c, text, pos - w, pos, true, &e, nested, np);
                    }
                    if (!(in.positive ? m : !m)) {
                        ok = false;
                        break;
                    }
                    // 子程序就内联在 [b,c)：断言是零宽的，主程序必须跳到 c。
                    // 若只是 ++pc，就会走进子程序，把 (?=x) 的 x 当普通消耗指令再吃一遍
                    // —— 表现为"不报错但命中数和 span 全错"。
                    pc = in.c;
                    continue;
                }
                case Instr::Match:
                    break;
            }
            if (ok) {
                ++pc;
                continue;
            }
        } else if (checkEnd && pos != mustEndAt) {
            ok = false;  // 定宽 lookbehind：必须正好停在目标位置
        } else {
            if (outEnd) *outEnd = pos;
            return true;
        }

        // 失败 → 弹出回溯点
        if (stack.empty()) return false;
        Frame fr = stack.back();
        stack.pop_back();
        pc = fr.pc;
        pos = fr.pos;
        if (marks) memcpy(marks, fr.marks, sizeof(fr.marks));
    }
}

bool Matcher::searchInto(const std::u32string& text, size_t start, size_t& outStart,
                         size_t& outEnd, std::vector<Frame>& stack, int32_t* marks) const {
    const size_t n = text.size();
    for (size_t s = start; s <= n; ++s) {
        stack.clear();
        if (marks)
            for (int k = 0; k < kMarkCount; ++k) marks[k] = -1;
        size_t e = 0;
        if (runRange(0, static_cast<int>(prog_.size()), text, s, 0, false, &e, stack, marks)) {
            outStart = s;
            outEnd = e;
            return true;
        }
    }
    return false;
}

bool Matcher::searchFrom(const std::u32string& text, size_t start, size_t& outStart,
                         size_t& outEnd) const {
    if (empty_) return false;
    const size_t n = text.size();
    if (kind_ != Kind::Regex) {
        const size_t L = lit_.size();
        if (L == 0) {
            outStart = outEnd = (start <= n ? start : n);
            return start <= n;
        }
        for (size_t s = start; s + L <= n; ++s) {
            uint32_t c0 = ignoreCase_ ? cpToLower(text[s]) : text[s];
            if (c0 != litKey_[0]) continue;
            size_t k = 1;
            for (; k < L; ++k) {
                uint32_t c = ignoreCase_ ? cpToLower(text[s + k]) : text[s + k];
                if (c != litKey_[k]) break;
            }
            if (k != L) continue;
            if (kind_ == Kind::LiteralWholeWord) {
                if (s > 0 && isWordCp(text[s - 1])) continue;
                if (s + L < n && isWordCp(text[s + L])) continue;
            }
            outStart = s;
            outEnd = s + L;
            return true;
        }
        return false;
    }
    std::vector<Frame> stack;
    int32_t marks[kMarkCount];
    return searchInto(text, start, outStart, outEnd, stack, hasBackref_ ? marks : nullptr);
}

bool Matcher::matches(const std::u32string& text) const {
    size_t s = 0, e = 0;
    return searchFrom(text, 0, s, e);
}

void Matcher::finditer(const std::u32string& text,
                       const std::function<void(size_t, size_t)>& fn) const {
    if (empty_) return;
    const size_t n = text.size();
    if (kind_ != Kind::Regex) {
        const size_t L = lit_.size();
        if (L == 0) return;
        size_t pos = 0;
        while (pos + L <= n) {
            uint32_t c0 = ignoreCase_ ? cpToLower(text[pos]) : text[pos];
            if (c0 != litKey_[0]) {
                ++pos;
                continue;
            }
            size_t k = 1;
            for (; k < L; ++k) {
                uint32_t c = ignoreCase_ ? cpToLower(text[pos + k]) : text[pos + k];
                if (c != litKey_[k]) break;
            }
            if (k == L) {
                bool boundaryOk = true;
                if (kind_ == Kind::LiteralWholeWord) {
                    if (pos > 0 && isWordCp(text[pos - 1])) boundaryOk = false;
                    else if (pos + L < n && isWordCp(text[pos + L])) boundaryOk = false;
                }
                if (boundaryOk) {
                    fn(pos, pos + L);
                    pos += L;
                    continue;
                }
            }
            ++pos;
        }
        return;
    }
    std::vector<Frame> stack;
    int32_t marks[kMarkCount];
    size_t pos = 0, s = 0, e = 0;
    while (pos <= n) {
        if (!searchInto(text, pos, s, e, stack, hasBackref_ ? marks : nullptr)) break;
        fn(s, e);
        pos = (s == e) ? e + 1 : e;  // 空匹配前进 1，与 Python finditer 一致
    }
}

// ---------------------------------------------------------------- 构造

bool Matcher::build(const std::string& query, bool useRegex, bool wholeWord, bool caseSensitive,
                    Matcher& out, std::string& error) {
    out = Matcher();
    if (query.empty()) {
        error = "请输入要搜索的内容";
        return false;
    }
    out.pattern_ = query;
    out.ignoreCase_ = !caseSensitive;

    if (!useRegex) {
        // 字面量：不必真的去 re.escape 再编译，直接走子串快路径（语义等价）
        out.kind_ = wholeWord ? Kind::LiteralWholeWord : Kind::Literal;
        std::u32string u = utf8ToU32(query);
        out.lit_.assign(u.begin(), u.end());
        out.litKey_.resize(out.lit_.size());
        for (size_t i = 0; i < out.lit_.size(); ++i) {
            uint32_t c = out.lit_[i];
            out.lit_[i] = c;
            out.litKey_[i] = caseSensitive ? c : cpToLower(c);
        }
        out.empty_ = false;
        return true;
    }

    std::string wrapped;
    if (wholeWord) {
        wrapped.reserve(query.size() + 16);
        wrapped.append("(?<!");
        wrapped.push_back(static_cast<char>(kBackslash));  // \w
        wrapped.append("w)(?:");
        wrapped.append(query);
        wrapped.append(")(?!");
        wrapped.push_back(static_cast<char>(kBackslash));
        wrapped.append("w)");
    }
    const std::string& patUtf8 = wholeWord ? wrapped : query;
    std::u32string pat = utf8ToU32(patUtf8);

    Plan plan;
    Parser parser(plan, pat, !caseSensitive);
    if (!parser.run()) {
        error = parser.error();
        return false;
    }
    // 编译器要据此决定是否发射捕获标记，必须在 compile() 之前设好
    plan.hasBackref = parser.hasBackref();
    Compiler compiler(parser.ast(), plan);
    if (!compiler.compile(parser.root())) {
        error = compiler.error();
        return false;
    }
    out.kind_ = Kind::Regex;
    out.prog_ = std::move(plan.prog);
    out.classes_ = std::move(plan.classes);
    out.groupCount_ = parser.groupCount();
    out.hasBackref_ = parser.hasBackref();
    out.empty_ = false;
    return true;
}

}  // namespace sf

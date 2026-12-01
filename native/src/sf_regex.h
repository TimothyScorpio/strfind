// sf_regex.h —— 自研回溯正则引擎（Python re 的常用子集）+ 匹配器。
//
// 为什么不用 std::regex：
//   1. ECMAScript 语法**不支持 lookbehind**，而本项目的"全词"正是
//      ``(?<!\w)(?:…)(?!\\w)``（用 lookaround 而非 \b：\b 对 "-foo-"、中英混排的
//      边界判定不符合直觉）；
//   2. ``\w \d \s`` 必须与 Python3 的 Unicode 语义一致（内置表，见 sf_unicode.cpp）；
//   3. MSVC 的 <regex> 会往 exe 里塞进大量模板代码，与"最小体积"目标相反。
//
// 默认路径（字面量搜索）走 Literal / LiteralWholeWord 快路径，完全不进虚拟机；
// 勾选"正则"时才用字节码 + 显式回溯栈。语义对齐 Python ``finditer``：
// 非重叠、最左优先、空匹配后前进 1 个码点。
//
// 线程安全：Matcher 会被多个 worker 线程共享（与 Python 的 re.Pattern 一样），
// 编译后没有任何可变状态；回溯栈与捕获数组由调用方按次传入。
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace sf {

class Matcher {
  public:
    Matcher() = default;

    // 复刻 engine.compile_query：
    //   body = useRegex ? query : escape(query)
    //   全词时包一层 (?<!\w)(?:body)(?!\\w)
    //   caseSensitive == false 时打开 IGNORECASE
    // 失败（空串 / 正则非法）返回 false，error 给出可直接显示的中文原因。
    static bool build(const std::string& query, bool useRegex, bool wholeWord,
                      bool caseSensitive, Matcher& out, std::string& error);

    // 逐次回调 (start, end)：码点下标半开区间，与 Python re 的 span 一致
    void finditer(const std::u32string& text,
                  const std::function<void(size_t, size_t)>& fn) const;
    bool matches(const std::u32string& text) const;
    // 从 start 起的最左匹配
    bool searchFrom(const std::u32string& text, size_t start, size_t& outStart,
                    size_t& outEnd) const;

    bool empty() const { return empty_; }
    bool isRegex() const { return kind_ == Kind::Regex; }
    const std::string& patternText() const { return pattern_; }

    // ---- 编译产物（数据结构对外可见，供 sf_regex.cpp 里的解析器填写）----
    struct Instr {
        enum Op : uint8_t {
            Char,       // a=码点, fold=忽略大小写
            Any,        // '.'（a=1 表示 (?s)，可匹配换行）
            Class,      // b=字符类下标；a 的 bit0=fold bit1=ascii
            Mark,       // b=捕获槽
            Backref,    // b=捕获槽
            Jmp,        // b=目标
            Split,      // b=优先分支, c=回退分支
            Assert,     // a=0:^ 1:$ 2:\A 3:\Z 4:\b 5:\B；fold=该断点在 (?m) 下编译
            LookAhead,  // [b,c) 子程序, positive
            LookBack,   // [b,c) 子程序, 定宽 a, positive
            Match,
        };
        Op op = Match;
        uint32_t a = 0;
        int b = 0;
        int c = 0;
        bool fold = false;
        bool positive = true;
    };
    struct ClassRange {
        uint32_t lo = 0, hi = 0;
        int cpClass = 0;   // 0=普通区间 1=\d 2=\w 3=\s
        bool neg = false;  // \D \W \S 这类取反类别
    };
    struct ClassDef {
        std::vector<ClassRange> items;
        bool neg = false;
        bool fold = false;   // 该字符类在 IGNORECASE 下编译
        bool ascii = false;  // (?a) 下 \w \d \s 退化为 ASCII 集
    };
    struct Plan {
        std::vector<Instr> prog;
        std::vector<ClassDef> classes;
        int groupCount = 0;
        bool hasBackref = false;
    };

  private:
    enum class Kind { Literal, LiteralWholeWord, Regex };

    struct Frame {
        int pc = 0;
        size_t pos = 0;
        // 捕获槽：前半存"开始位置"，后半存"结束位置"（反向引用需要组的范围）
        int32_t marks[66];
    };

    bool runRange(int lo, int hi, const std::u32string& text, size_t start, size_t mustEndAt,
                  bool checkEnd, size_t* outEnd, std::vector<Frame>& stack,
                  int32_t* marks) const;
    bool searchInto(const std::u32string& text, size_t start, size_t& outStart, size_t& outEnd,
                    std::vector<Frame>& stack, int32_t* marks) const;
    bool classMatches(int idx, uint32_t cp) const;
    bool charEqual(bool fold, uint32_t want, uint32_t got) const;
    static bool isWordAt(const std::u32string& t, size_t i, size_t n);

    Kind kind_ = Kind::Literal;
    bool empty_ = true;
    bool ignoreCase_ = false;
    bool hasBackref_ = false;
    int groupCount_ = 0;
    std::string pattern_;
    std::vector<uint32_t> lit_;     // 字面量模式的码点
    std::vector<uint32_t> litKey_;  // 文本侧折叠值（与 lit_ 等长）
    std::vector<Instr> prog_;
    std::vector<ClassDef> classes_;
};

}  // namespace sf

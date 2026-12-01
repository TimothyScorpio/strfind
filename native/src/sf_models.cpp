// sf_models.cpp —— 数据模型的辅助函数（对应 strfind/models.py 里的纯函数）。
#include "sf_models.h"

#include <algorithm>

#include "sf_util.h"

namespace sf {

std::vector<std::string> defaultExcludeDirs() {
    static const char* kDirs[] = {
        ".git",
        ".hg",
        ".svn",
        "node_modules",
        "__pycache__",
        ".mypy_cache",
        ".pytest_cache",
        ".ruff_cache",
        ".venv",
        "venv",
        "env",
        "build",
        "dist",
        ".tox",
        ".idea",
        ".vs",
        ".vscode",
        ".gradle",
        ".next",
        ".nuxt",
        "target",
        ".cache",
        "site-packages",
        "$recycle.bin",
        "system volume information",
        "appdata",
    };
    return std::vector<std::string>(kDirs, kDirs + sizeof(kDirs) / sizeof(kDirs[0]));
}

int64_t SearchOptions::maxBytes() const {
    double v = maxFileMb * 1048576.0;
    if (v < 0) v = 0;
    return static_cast<int64_t>(v);  // 与 Python int() 一样向零截断
}

std::string SearchOptions::describe() const {
    std::string out = useRegex ? "正则" : "字面量";
    out += " / ";
    out += caseSensitive ? "区分大小写" : "忽略大小写";
    if (wholeWord) out += " / 全词";
    return out;
}

const std::vector<std::string>& SearchOptions::excludeDirsOrDefault() const {
    static const std::vector<std::string> kDefault = defaultExcludeDirs();
    return excludeDirs.empty() ? kDefault : excludeDirs;
}

void SearchStats::addError(const std::string& p, const std::string& message, size_t limit) {
    if (errors.size() < limit) errors.push_back(std::make_pair(p, message));
}

std::vector<std::string> parseGlobList(const std::string& text) {
    std::vector<std::string> out;
    std::vector<std::string> tokens = splitGlobTokens(text);
    for (size_t i = 0; i < tokens.size(); ++i) {
        std::string tok = trimAscii(tokens[i]);
        while (!tok.empty() && (tok.front() == ',' || tok.front() == ';')) tok.erase(tok.begin());
        while (!tok.empty() && (tok.back() == ',' || tok.back() == ';')) tok.pop_back();
        if (tok.empty()) continue;
        if (tok.find('*') == std::string::npos && tok.find('?') == std::string::npos &&
            tok.find('.') == std::string::npos)
            tok = "*." + tok;
        if (std::find(out.begin(), out.end(), tok) == out.end()) out.push_back(tok);
    }
    return out;
}

std::string makeExcerpt(const std::u32string& line, const std::vector<std::pair<int, int>>& spans,
                        int width) {
    if (static_cast<int>(line.size()) <= width) return u32ToUtf8(u32Strip(line));
    size_t start = spans.empty() ? 0 : static_cast<size_t>(spans[0].first);
    size_t w = static_cast<size_t>(width);
    size_t left = start > w / 3 ? start - w / 3 : 0;
    size_t right = left + w;
    if (right > line.size()) right = line.size();
    left = right > w ? right - w : 0;
    std::string prefix = left > 0 ? "…" : "";
    std::string suffix = right < line.size() ? "…" : "";
    return prefix + u32ToUtf8(u32Strip(line.substr(left, right - left))) + suffix;
}

}  // namespace sf

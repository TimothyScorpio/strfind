// sf_models.h —— 数据模型：搜索选项与结果结构（不依赖界面，CLI 与测试直接复用）。
// 对应 strfind/models.py。
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace sf {

// 默认跳过的目录名（大小写不敏感比较），顺序与 Python 版一致
std::vector<std::string> defaultExcludeDirs();

// 行摘要最大长度
constexpr int kExcerptWidth = 240;
// 单个文件最多保存多少个逐行命中（计数不受影响），防止一个文件耗尽内存
constexpr int kMaxHitsPerFile = 5000;

struct SearchOptions {
    std::string root;
    std::string query;

    // 匹配语义 (R2)
    bool caseSensitive = false;
    bool wholeWord = false;
    bool useRegex = false;

    // 上下文预览 (R3)
    int contextBefore = 10;
    int contextAfter = 10;

    // 过滤
    std::vector<std::string> includeGlobs;
    std::vector<std::string> excludeGlobs;
    std::vector<std::string> excludeDirs;  // 空 = 用 defaultExcludeDirs()
    bool recursive = true;
    bool skipBinary = true;
    double maxFileMb = 10.0;
    std::string encoding;  // 空 = 自动探测

    // 资源上限
    int maxFiles = 0;  // 0 = 不限
    int workers = 0;   // 0 = 自动

    // int(max_file_mb * 1024 * 1024)，与 Python 的截断行为一致
    int64_t maxBytes() const;
    // "字面量 / 忽略大小写"（+ " / 全词"），用于窗口标题与状态栏
    std::string describe() const;
    const std::vector<std::string>& excludeDirsOrDefault() const;
};

struct LineHit {
    int lineNo = 0;   // 1-based
    int count = 0;    // 本行出现次数 (R4)
    // 行内码点半开区间，供高亮
    std::vector<std::pair<int, int>> spans;
    std::string excerpt;
};

struct FileHit {
    std::string path;
    std::string encoding;
    int occurrences = 0;  // R4 该文件出现总次数
    std::vector<LineHit> hits;
    int totalHitLines = 0;  // hits 被截断时保证计数准确
    bool truncatedHits = false;

    int hitLines() const { return totalHitLines > 0 ? totalHitLines : static_cast<int>(hits.size()); }
};

struct SearchStats {
    int64_t filesScanned = 0;
    int64_t filesMatched = 0;
    int64_t occurrences = 0;
    int64_t matchedLines = 0;
    int64_t bytesRead = 0;
    double elapsedS = 0.0;
    std::vector<std::pair<std::string, std::string>> errors;  // (路径, 原因)
    int64_t skipped = 0;
    int64_t dirsPruned = 0;
    bool cancelled = false;
    bool limitReached = false;

    void addError(const std::string& path, const std::string& message, size_t limit = 50);
};

// "*.py,*.md" / "*.py *.md" / "py" → ["*.py", "*.md"]（只写扩展名时自动补 *.）
std::vector<std::string> parseGlobList(const std::string& text);

// 就近包含首个匹配点的行摘要，避免超长行把界面撑爆
std::string makeExcerpt(const std::u32string& line, const std::vector<std::pair<int, int>>& spans,
                        int width = kExcerptWidth);

// 搜索类错误（正则非法 / 目录不存在 / 空关键字），消息文本可直接显示
struct SearchError {
    std::string message;
};

}  // namespace sf

// sf_engine.h —— 搜索引擎：目录遍历 → 并行单文件匹配 → 流式结果（GUI 与 CLI 共用）。
//
// 对应 strfind/engine.py：本模块不依赖窗口系统，可单线程同步调用（CLI / 测试），
// 也可由界面放到后台线程里跑。Matcher 编译一次、多线程共享（它没有可变状态）。
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

#include "sf_models.h"
#include "sf_regex.h"

namespace sf {

// fnmatch.fnmatch(name, pattern) 的等价实现：Windows 下大小写不敏感，
// * 匹配任意字符（含 "."），? 匹配单个字符，[seq] / [!seq] 字符类。
bool fnmatch(const std::string& name, const std::string& pattern);
bool matchGlobs(const std::string& name, const std::vector<std::string>& globs);

struct TaskResult {
    std::string path;
    FileHit hit;
    bool hasHit = false;
    // "" / "binary" / "too-large" / "empty" / 其它 = 错误信息
    std::string note;
    int64_t bytesRead = 0;
};

class SearchEngine {
  public:
    // 编译匹配模式（对应 Python 构造期 compile_query 抛 SearchError）；
    // 失败返回 false，error 已带 "正则表达式错误：" 前缀，可直接显示。
    static bool create(const SearchOptions& opts, std::string& error, SearchEngine& out);

    const SearchOptions& options() const { return opts_; }
    const Matcher& matcher() const { return matcher_; }
    SearchStats& stats() { return stats_; }
    const SearchStats& stats() const { return stats_; }
    int workers() const;

    // 执行一次完整搜索，阻塞到完成 / 取消，返回统计。
    // onFile / onProgress 在本线程回调；cancel 可为 nullptr。
    SearchStats search(const std::function<void(const FileHit&)>& onFile,
                       const std::function<void(const SearchStats&)>& onProgress,
                       const std::atomic<bool>* cancel, double progressInterval = 0.2);

    // 单文件匹配（worker 线程调用；纯函数，可单测）
    static TaskResult searchFile(const std::string& path, int64_t size, const Matcher& matcher,
                                 const SearchOptions& opts);

  private:
    SearchOptions opts_;
    Matcher matcher_;
    SearchStats stats_;
};

// 遍历目录，对每个通过的产出 (路径, 字节数)。sink 返回 false 表示提前结束遍历。
// 目录裁剪（大小写不敏感 + 一律跳过 "$…"）、体积与 glob 过滤都在这里，与 Python 的
// iter_files 一致：空文件与超大文件**照样产出**，由 search_file 标记 empty / too-large。
void walkFiles(const std::string& root, const SearchOptions& opts,
               const std::atomic<bool>* cancel,
               const std::function<bool(const std::string&, int64_t)>& sink,
               const std::function<void(const std::string&, const std::string&)>& onError,
               int64_t* dirsPruned = nullptr);

}  // namespace sf

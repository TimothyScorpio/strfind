// sf_engine.cpp —— 目录遍历 + 线程池 + 单文件匹配（sf_engine.h 的实现）。
#include "sf_engine.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <set>
#include <thread>

#include "sf_text.h"
#include "sf_util.h"

namespace sf {
namespace {

// 单字符前进一个 UTF-8 码点（fnmatch 的 '?' 要按字符而不是按字节）
size_t nextCp(const std::string& s, size_t i) {
    if (i >= s.size()) return s.size();
    unsigned char c = static_cast<unsigned char>(s[i]);
    size_t step = 1;
    if ((c & 0xE0) == 0xC0) step = 2;
    else if ((c & 0xF0) == 0xE0) step = 3;
    else if ((c & 0xF8) == 0xF0) step = 4;
    size_t j = i + step;
    return j > s.size() ? i + 1 : j;
}

bool matchHere(const std::string& n, size_t i, const std::string& p, size_t j) {
    while (j < p.size()) {
        char pc = p[j];
        if (pc == '*') {
            while (j + 1 < p.size() && p[j + 1] == '*') ++j;
            if (j + 1 >= p.size()) return true;  // 结尾 * 吃掉剩余
            for (size_t k = i;; k = (k < n.size() ? nextCp(n, k) : n.size() + 1)) {
                if (matchHere(n, k, p, j + 1)) return true;
                if (k > n.size()) break;
                if (k == n.size()) break;
            }
            return false;
        }
        if (pc == '?') {
            if (i >= n.size()) return false;
            i = nextCp(n, i);
            ++j;
            continue;
        }
        if (pc == '[') {
            size_t k = j + 1;
            bool neg = false;
            if (k < p.size() && (p[k] == '!' || p[k] == '^')) {
                neg = true;
                ++k;
            }
            bool matched = false;
            bool first = true;
            while (k < p.size() && (p[k] != ']' || first)) {
                first = false;
                if (k + 2 < p.size() && p[k + 1] == '-' && p[k + 2] != ']') {
                    if (i < n.size() && n[i] >= p[k] && n[i] <= p[k + 2]) matched = true;
                    k += 3;
                } else {
                    if (i < n.size() && n[i] == p[k]) matched = true;
                    ++k;
                }
            }
            if (k >= p.size()) {  // 未闭合：'[' 当字面量（与 fnmatch.translate 一致）
                if (i >= n.size() || n[i] != '[') return false;
                ++i;
                ++j;
                continue;
            }
            if (matched == neg || i >= n.size()) return false;
            i = nextCp(n, i);
            j = k + 1;
            continue;
        }
        if (i >= n.size() || n[i] != pc) return false;
        ++i;
        ++j;
    }
    return i == n.size();
}

// ---------------------------------------------------------------- 目录遍历

struct WalkCtx {
    const SearchOptions* opts = nullptr;
    const std::atomic<bool>* cancel = nullptr;
    const std::function<bool(const std::string&, int64_t)>* sink = nullptr;
    const std::function<void(const std::string&, const std::string&)>* onError = nullptr;
    std::set<std::string> exclLower;
    bool stopped = false;
};

bool cancelled(const WalkCtx& c) { return c.cancel && c.cancel->load(std::memory_order_relaxed); }

void walkDir(WalkCtx& ctx, const std::string& dirpath, bool isRoot) {
    if (ctx.stopped || cancelled(ctx)) return;
    std::wstring w = utf8ToUtf16(path::join(dirpath, "*"));
    WIN32_FIND_DATAW fd{};
    HANDLE h = ::FindFirstFileW(w.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) {
        if (ctx.onError) (*ctx.onError)(dirpath, osErrorMessage(::GetLastError()));
        return;
    }
    std::vector<std::pair<std::string, DWORD>> subdirs;  // (名字, 属性)
    do {
        std::string name = utf16ToUtf8(fd.cFileName);
        if (name == "." || name == "..") continue;
        bool isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (isDir) {
            subdirs.push_back(std::make_pair(name, fd.dwFileAttributes));
            continue;
        }
        if (cancelled(ctx)) break;
        const std::vector<std::string>& ex = ctx.opts->excludeGlobs;
        const std::vector<std::string>& inc = ctx.opts->includeGlobs;
        if (!ex.empty() && matchGlobs(name, ex)) continue;
        if (!inc.empty() && !matchGlobs(name, inc)) continue;
        LARGE_INTEGER li;
        li.HighPart = fd.nFileSizeHigh;
        li.LowPart = fd.nFileSizeLow;
        if (!(*ctx.sink)(path::join(dirpath, name), static_cast<int64_t>(li.QuadPart))) {
            ctx.stopped = true;
            break;
        }
    } while (::FindNextFileW(h, &fd));
    ::FindClose(h);

    if (ctx.stopped || cancelled(ctx)) return;
    if (!ctx.opts->recursive && isRoot) return;  // 非递归：只保留根目录一层文件
    for (size_t i = 0; i < subdirs.size(); ++i) {
        if (ctx.stopped || cancelled(ctx)) return;
        const std::string& name = subdirs[i].first;
        std::string lower = utf8Lower(name);
        if (ctx.exclLower.count(lower)) continue;
        if (!name.empty() && name[0] == '$') continue;
        if (isReparsePoint(subdirs[i].second)) continue;  // os.walk(followlinks=False)
        walkDir(ctx, path::join(dirpath, name), false);
    }
}

// ---------------------------------------------------------------- 线程池

class Pool {
  public:
    explicit Pool(int n) {
        if (n < 1) n = 1;
        for (int i = 0; i < n; ++i) threads_.push_back(std::thread([this] { loop(); }));
    }
    ~Pool() {
        {
            std::lock_guard<std::mutex> g(mu_);
            stop_ = true;
        }
        cv_.notify_all();
        for (size_t i = 0; i < threads_.size(); ++i)
            if (threads_[i].joinable()) threads_[i].join();
    }
    void submit(std::function<void()> f) {
        {
            std::lock_guard<std::mutex> g(mu_);
            q_.push_back(std::move(f));
        }
        cv_.notify_one();
    }
    // 队列排空且没有正在执行的任务
    void waitIdle() {
        std::unique_lock<std::mutex> l(mu_);
        idleCv_.wait(l, [this] { return q_.empty() && running_ == 0; });
    }

  private:
    void loop() {
        for (;;) {
            std::function<void()> f;
            {
                std::unique_lock<std::mutex> l(mu_);
                cv_.wait(l, [this] { return stop_ || !q_.empty(); });
                if (q_.empty()) {
                    if (stop_) return;
                    continue;
                }
                f = std::move(q_.front());
                q_.pop_front();
                ++running_;
            }
            f();
            {
                std::lock_guard<std::mutex> g(mu_);
                --running_;
            }
            idleCv_.notify_all();
        }
    }

    std::vector<std::thread> threads_;
    std::deque<std::function<void()>> q_;
    std::mutex mu_;
    std::condition_variable cv_;
    std::condition_variable idleCv_;
    bool stop_ = false;
    int running_ = 0;
};

}  // namespace

// ---------------------------------------------------------------- fnmatch

bool fnmatch(const std::string& name, const std::string& pattern) {
    // Windows 下 fnmatch.fnmatch 会先 normcase（转小写、/ 转换 \）再比较
    std::string n = utf8Lower(name);
    std::string p = utf8Lower(pattern);
    for (size_t i = 0; i < p.size(); ++i)
        if (p[i] == '/') p[i] = '\\';
    return matchHere(n, 0, p, 0);
}

bool matchGlobs(const std::string& name, const std::vector<std::string>& globs) {
    for (size_t i = 0; i < globs.size(); ++i)
        if (fnmatch(name, globs[i])) return true;
    return false;
}

// ---------------------------------------------------------------- 遍历

void walkFiles(const std::string& root, const SearchOptions& opts,
               const std::atomic<bool>* cancel,
               const std::function<bool(const std::string&, int64_t)>& sink,
               const std::function<void(const std::string&, const std::string&)>& onError,
               int64_t* dirsPruned) {
    (void)dirsPruned;
    WalkCtx ctx;
    ctx.opts = &opts;
    ctx.cancel = cancel;
    ctx.sink = &sink;
    ctx.onError = &onError;
    const std::vector<std::string>& ex = opts.excludeDirsOrDefault();
    for (size_t i = 0; i < ex.size(); ++i)
        if (!ex[i].empty()) ctx.exclLower.insert(utf8Lower(ex[i]));
    walkDir(ctx, root, true);
}

// ---------------------------------------------------------------- 单文件

TaskResult SearchEngine::searchFile(const std::string& p, int64_t size, const Matcher& matcher,
                                    const SearchOptions& opts) {
    TaskResult r;
    r.path = p;
    int64_t maxBytes = opts.maxBytes();
    if (size == 0) {
        r.note = "empty";
        return r;
    }
    if (size > maxBytes) {
        r.note = "too-large";
        return r;
    }
    std::string data;
    if (!readWholeFile(p, data, maxBytes + 1)) {
        r.note = lastOSErrorMessage();
        return r;
    }
    r.bytesRead = static_cast<int64_t>(data.size());
    if (opts.skipBinary) {
        size_t n = data.size() < text::kSniffSize ? data.size() : text::kSniffSize;
        if (text::sniffIsBinary(data.data(), n)) {
            r.note = "binary";
            return r;
        }
    }
    std::string text, enc;
    const std::string* forced = opts.encoding.empty() ? nullptr : &opts.encoding;
    text::decodeBytes(data, forced, text, enc);
    std::vector<std::string> lines = text::splitLines(text);

    std::vector<LineHit> hits;
    int occurrences = 0, totalHitLines = 0;
    bool truncated = false;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (lines[i].empty()) continue;
        std::u32string line = utf8ToU32(lines[i]);
        std::vector<std::pair<int, int>> spans;
        matcher.finditer(line, [&](size_t s, size_t e) {
            spans.push_back(std::make_pair(static_cast<int>(s), static_cast<int>(e)));
        });
        if (spans.empty()) continue;
        occurrences += static_cast<int>(spans.size());
        ++totalHitLines;
        if (static_cast<int>(hits.size()) < kMaxHitsPerFile) {
            LineHit lh;
            lh.lineNo = static_cast<int>(i) + 1;
            lh.count = static_cast<int>(spans.size());
            lh.spans = std::move(spans);
            lh.excerpt = makeExcerpt(line, lh.spans);
            hits.push_back(std::move(lh));
        } else {
            truncated = true;
        }
    }
    if (hits.empty()) return r;
    r.hasHit = true;
    r.hit.path = p;
    r.hit.encoding = enc;
    r.hit.occurrences = occurrences;
    r.hit.hits = std::move(hits);
    r.hit.totalHitLines = totalHitLines;
    r.hit.truncatedHits = truncated;
    return r;
}

// ---------------------------------------------------------------- 搜索引擎

bool SearchEngine::create(const SearchOptions& opts, std::string& error, SearchEngine& out) {
    out = SearchEngine();
    out.opts_ = opts;
    std::string msg;
    if (!Matcher::build(opts.query, opts.useRegex, opts.wholeWord, opts.caseSensitive,
                        out.matcher_, msg)) {
        // 与 Python 一致：空关键字直接给原文；其它（正则非法）加"正则表达式错误："前缀
        error = opts.query.empty() ? msg : "正则表达式错误：" + msg;
        return false;
    }
    return true;
}

int SearchEngine::workers() const {
    int n = opts_.workers;
    if (n > 0) return n < 32 ? n : 32;
    SYSTEM_INFO si{};
    ::GetSystemInfo(&si);
    int cpu = static_cast<int>(si.dwNumberOfProcessors);
    if (cpu < 1) cpu = 1;
    int v = cpu * 2;
    if (v > 8) v = 8;
    if (v < 2) v = 2;
    return v;
}

SearchStats SearchEngine::search(const std::function<void(const FileHit&)>& onFile,
                                 const std::function<void(const SearchStats&)>& onProgress,
                                 const std::atomic<bool>* cancel, double progressInterval) {
    stats_ = SearchStats();
    auto t0 = std::chrono::steady_clock::now();
    auto elapsed = [&t0]() {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    };
    double lastTick = 0.0;

    auto emitProgress = [&](bool force) {
        if (!onProgress) return;
        double now = elapsed();
        if (!force && now - lastTick < progressInterval) return;
        lastTick = now;
        SearchStats snap = stats_;
        snap.elapsedS = now;
        onProgress(snap);
    };

    auto absorb = [&](TaskResult& res) {
        ++stats_.filesScanned;
        stats_.bytesRead += res.bytesRead;
        if (!res.note.empty()) {
            if (res.note == "binary" || res.note == "empty" || res.note == "too-large")
                ++stats_.skipped;
            else
                stats_.addError(res.path, res.note);
            return;
        }
        if (!res.hasHit) return;
        ++stats_.filesMatched;
        stats_.occurrences += res.hit.occurrences;
        stats_.matchedLines += res.hit.hitLines();
        if (onFile) onFile(res.hit);
    };

    const int nw = workers();
    const int maxInflight = nw * 4;
    const int limit = opts_.maxFiles > 0 ? opts_.maxFiles : 0;
    std::mutex mu;
    std::deque<TaskResult> inbox;
    std::atomic<int> inflight(0);
    {
        Pool pool(nw);
        auto drain = [&](bool honorLimit) {
            std::deque<TaskResult> local;
            {
                std::lock_guard<std::mutex> g(mu);
                local.swap(inbox);
            }
            for (size_t i = 0; i < local.size(); ++i) {
                absorb(local[i]);
                inflight.fetch_sub(1, std::memory_order_relaxed);
                // 与 Python 的最终 as_completed 循环一致：到达上限就停止吸收并标记
                if (honorLimit && limit && stats_.filesMatched >= limit) {
                    stats_.limitReached = true;
                    return;
                }
            }
        };

        walkFiles(
            opts_.root, opts_, cancel,
            [&](const std::string& p, int64_t sz) -> bool {
                if (cancel && cancel->load(std::memory_order_relaxed)) return false;
                while (inflight.load(std::memory_order_relaxed) >= maxInflight) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    drain(false);
                    emitProgress(false);
                }
                inflight.fetch_add(1, std::memory_order_relaxed);
                const Matcher* m = &matcher_;
                const SearchOptions* o = &opts_;
                std::string copy = p;
                pool.submit([copy, sz, m, o, &mu, &inbox]() {
                    TaskResult r = SearchEngine::searchFile(copy, sz, *m, *o);
                    std::lock_guard<std::mutex> g(mu);
                    inbox.push_back(std::move(r));
                });
                emitProgress(false);
                if (limit && stats_.filesMatched >= limit) {
                    stats_.limitReached = true;
                    return false;
                }
                return true;
            },
            [&](const std::string& p, const std::string& msg) { stats_.addError(p, msg); });

        pool.waitIdle();
        drain(true);
    }

    stats_.cancelled = cancel && cancel->load(std::memory_order_relaxed);
    stats_.elapsedS = elapsed();
    emitProgress(true);
    return stats_;
}

}  // namespace sf

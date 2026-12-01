// sf_text.h —— 文本层：二进制探测、编码识别、按行号取上下文窗口（R3 的底层能力）。
//
// 与 Python 版 strfind/textutil.py 逐条对齐：
//   * 行号一律 1-based；换行只认 \n / \r\n / \r，不按 \x0b \x0c \u2028 拆行，
//     保证行号与 VS Code / Notepad++ 一致；
//   * 编码识别顺序：BOM → UTF-8 严格 → GB18030 严格 → cp1252 严格 → UTF-8 replace 兜底
//     （兜底时编码标签带 "?" 后缀，便于用户排查乱码文件）；
//   * 预览按"取窗口"读取，配合 TextCache 的 LRU，避免整目录文本常驻内存。
//
// 内部一律以 UTF-8 存行；只有非 UTF-8 编码的文件才经历一次解码转换。
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace sf {
namespace text {

// 预览时单行最大显示码点数（超出截断，避免一行几 MB 拖垮界面）
constexpr int kMaxLineDisplay = 2000;
// 判定二进制时探测的字节数
constexpr size_t kSniffSize = 4096;

// 取文件开头若干字节判断是否像二进制
bool sniffIsBinary(const char* data, size_t len);
inline bool sniffIsBinary(const std::string& head) {
    return sniffIsBinary(head.data(), head.size());
}

// 解码字节流 → (UTF-8 文本, 编码标签)。
// forced 非空时优先按它解码，失败（未知编码名或解码错误）则回退自动探测。
void decodeBytes(const std::string& data, const std::string* forced, std::string& outText,
                 std::string& outEnc);

// 按 \n（并归一化 \r\n / \r）拆行；文件末尾换行不产生多余空行。
std::vector<std::string> splitLines(const std::string& utf8Text);

struct ReadResult {
    std::vector<std::string> lines;
    std::string encoding;
    int64_t bytesRead = 0;
    bool truncated = false;
    bool ok = true;
    // 打开失败时的 strerror 文本（对齐 Python OSError.strerror）
    std::string osError;
    // 1=不存在 2=权限 3=其它，供 read_window 产出与 Python 相同的提示文案
    int errorKind = 0;
};

ReadResult readLines(const std::string& path, const std::string* forced = nullptr,
                     const int64_t* maxBytes = nullptr);

struct Window {
    std::string path;
    std::string encoding;
    std::vector<std::pair<int, std::string>> lines;  // (行号, 文本)
    int totalLines = 0;
    int firstLine = 0;
    int lastLine = 0;
    int centerLine = 0;
    bool truncated = false;
    std::string error;  // 空 == ok
    bool ok() const { return error.empty(); }
};

// 按 (路径, 修改时间, 体积) 缓存解码结果的 LRU
class TextCache {
  public:
    explicit TextCache(int capacity = 8);
    // 命中缓存则不重复读盘；maxBytes 非空时**不**读写缓存（对齐 Python 的实现）
    ReadResult lines(const std::string& path, const std::string* forced = nullptr,
                     const int64_t* maxBytes = nullptr);
    void clear();
    size_t size() const { return order_.size(); }

  private:
    struct Entry {
        uint64_t stamp = 0;
        int64_t size = 0;
        ReadResult result;
    };
    int capacity_;
    std::vector<std::string> order_;  // 最旧在前
    std::vector<std::pair<std::string, Entry>> data_;
};

// 取 center_line 上下 before/after 行（R3）。窗口裁剪到 [1, total]；
// 注意 first_line 用的是**未夹取**的 center（与 Python 现状一致，含 center 越界的怪癖）。
Window readWindow(const std::string& path, int centerLine, int before = 10, int after = 10,
                  const std::string* forced = nullptr, const int64_t* maxBytes = nullptr,
                  TextCache* cache = nullptr, int maxLineDisplay = kMaxLineDisplay);

}  // namespace text
}  // namespace sf

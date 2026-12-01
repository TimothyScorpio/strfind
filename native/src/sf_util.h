// sf_util.h —— 基础工具：UTF-8 编解码、大小写与字符类、路径、文件、进程。
//
// 全局约定：核心层一律用 **UTF-8 std::string**；只在调用 Win32 API 的边界转 UTF-16。
// UTF-8 的字节序与码点序一致，因此"按码点小写后 memcmp"等价于 Python 的 str.lower() 比较。
#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace sf {

constexpr uint32_t kReplacement = 0xFFFD;
constexpr unsigned char kReplacementUtf8[3] = {0xEF, 0xBF, 0xBD};

// ---------------------------------------------------------------- UTF / 码点

std::wstring utf8ToUtf16(const std::string& s);
std::string utf16ToUtf8(const std::wstring& s);
std::u32string utf8ToU32(const std::string& s);
std::string u32ToUtf8(const std::u32string& s);

void utf8Append(std::string& out, uint32_t cp);
// 在 s[i] 处解码一个码点，i 前进到下一码点（坏序列产出 U+FFFD）
uint32_t utf8Next(const std::string& s, size_t& i);
size_t utf8Length(const std::string& s);
size_t utf8ByteOffset(const std::string& s, size_t idx);
std::string utf8Substr(const std::string& s, size_t from, size_t to);

// 严格 UTF-8：拒绝过长编码 / 代理区 / >U+10FFFF / 截断（对齐 Python data.decode("utf-8")）
bool utf8DecodeStrict(const char* data, size_t len, std::u32string& out);
// 对齐 Python errors="replace"：坏序列里每个字节各产出一个 U+FFFD
void utf8DecodeReplace(const char* data, size_t len, std::u32string& out);

// ---------------------------------------------------------------- 大小写 / 字符类

uint32_t cpToLower(uint32_t cp);
uint32_t cpToUpper(uint32_t cp);
inline bool cpEqualFold(uint32_t a, uint32_t b) { return cpToLower(a) == cpToLower(b); }
std::string utf8Lower(const std::string& s);

// Python3 的 \w \d \s（Unicode 语义，内置表，不随 locale 改变）
bool isWordCp(uint32_t cp);
bool isDigitCp(uint32_t cp);
bool isSpaceCp(uint32_t cp);
bool isUpperCp(uint32_t cp);
bool isLowerCp(uint32_t cp);

// Python str.strip() 的空白集
bool isSpaceForStrip(uint32_t cp);
std::u32string u32Strip(const std::u32string& s);
std::string utf8Strip(const std::string& s);

// ---------------------------------------------------------------- 数值格式化

std::string fmtInt(int64_t v);
std::string fmtFixed(double v, int digits);
bool parseDouble(const std::string& s, double& out);
bool parseInt(const std::string& s, int64_t& out);

// ---------------------------------------------------------------- 字符串

std::vector<std::string> splitWhitespace(const std::string& s);
std::string joinStrings(const std::vector<std::string>& parts, const std::string& sep);
std::string trimAscii(const std::string& s);
bool startsWith(const std::string& s, const std::string& prefix);
bool endsWith(const std::string& s, const std::string& suffix);
bool endsWithCI(const std::string& s, const std::string& suffix);
bool iEquals(const std::string& a, const std::string& b);
void replaceAll(std::string& s, const std::string& from, const std::string& to);
// 按 [,;\s]+ 切分（models.parse_glob_list 用）
std::vector<std::string> splitGlobTokens(const std::string& s);
// shlex.split(s, posix=False)：只认 " 与 '，保留引号字符，不处理反斜杠转义
std::vector<std::string> shlexSplitWindows(const std::string& s);

// ---------------------------------------------------------------- 路径（ntpath 语义）

namespace path {
std::string join(const std::string& a, const std::string& b);
std::string basename(const std::string& p);
std::string dirname(const std::string& p);
std::string extname(const std::string& p);
std::string normpath(const std::string& p);
std::string abspath(const std::string& p);
std::string normcase(const std::string& p);
// 跨盘符时返回原路径（Python 抛 ValueError，调用方按原路径处理）
std::string relpath(const std::string& p, const std::string& start);
std::string expanduser(const std::string& p);
std::string withName(const std::string& p, const std::string& newName);
std::string withSuffix(const std::string& p, const std::string& newSuffix);
std::string currentDir();
std::string executablePath();
std::string tempDir();
std::string homeDir();
std::string getEnv(const char* name);
}  // namespace path

// ---------------------------------------------------------------- 文件系统

bool isDirectory(const std::string& p);
bool isRegularFile(const std::string& p);
bool pathExists(const std::string& p);
int64_t fileSize(const std::string& p);
// 修改时间（FILETIME 的 64 位原值），TextCache 用它做失效判定
bool lastWriteStamp(const std::string& p, uint64_t& out);
// 目录遍历用：条目是否重解析点（符号链接 / junction），os.walk(followlinks=False) 不进
bool isReparsePoint(DWORD attrs);

bool readWholeFile(const std::string& p, std::string& out, int64_t maxBytes = -1);
bool writeFileText(const std::string& p, const std::string& data, std::string& error);
bool ensureDirectory(const std::string& p, std::string& error);
bool removeFile(const std::string& p);
bool renameFile(const std::string& from, const std::string& to);
void removeTree(const std::string& p);

std::string osErrorMessage(DWORD winError);
std::string lastOSErrorMessage();

// ---------------------------------------------------------------- 进程

struct LaunchOutcome {
    bool ok = false;
    std::wstring commandLine;
    std::string error;
};
// 参数列表直接交给 CreateProcessW，不经过 shell；中文/空格/&/引号都安全。
// hideWindow=true 时加 CREATE_NO_WINDOW（只影响控制台程序）；否则不加——Win11 上
// CREATE_NO_WINDOW 会让记事本这类应用的启动器只起进程、不出窗口。
// cmd.exe /d /c 包装（我们内部为 .cmd/.bat 加的）仍然默认隐藏黑框。
LaunchOutcome launchProcess(const std::vector<std::string>& argv, const std::string& cwd,
                            bool hideWindow = true);
std::string quoteArgForCmdline(const std::string& arg);

void debugLog(const std::string& line);

}  // namespace sf

// sf_pathio.cpp —— ntpath 语义的路径处理、文件读写、进程启动（sf_util.h 的实现之一）。
//
// 路径全部按 Windows 语义处理：分隔符统一成反斜杠、大小写不敏感比较、支持盘符与 UNC。
#include "sf_util.h"

#include <string.h>

namespace sf {
namespace path {
namespace {

size_t driveLen(const std::string& p) {
    if (p.size() >= 2 && p[1] == ':') {
        if (p.size() >= 3 && (p[2] == '\\' || p[2] == '/')) return 3;
        return 2;
    }
    if (p.size() >= 2 && (p[0] == '\\' || p[0] == '/') && (p[1] == '\\' || p[1] == '/')) {
        // UNC 形式：两个反斜杠 + server + share（注释里不写反斜杠结尾，否则是行继续符）
        size_t i = 2;
        for (int part = 0; part < 2; ++part) {
            while (i < p.size() && p[i] != '\\' && p[i] != '/') ++i;
            while (i < p.size() && (p[i] == '\\' || p[i] == '/')) ++i;
        }
        return i;
    }
    return 0;
}

bool isRooted(const std::string& p) {
    if (p.size() >= 3 && p[1] == ':' && (p[2] == '\\' || p[2] == '/')) return true;
    return !p.empty() && (p[0] == '\\' || p[0] == '/');
}

}  // namespace

std::string join(const std::string& a, const std::string& b) {
    if (b.empty()) return a;
    if (isRooted(b)) return b;
    if (a.empty()) return b;
    char last = a.back();
    if (last == '\\' || last == '/') {
        if (a.size() >= 2 && a[a.size() - 2] == ':') return a + b;  // "C:" 之后不再补分隔符
        if (last == '/') return a.substr(0, a.size() - 1) + "\\" + b;
        return a + b;
    }
    return a + "\\" + b;
}

std::string basename(const std::string& p) {
    size_t sep = p.find_last_of("\\/");
    if (sep == std::string::npos) return p;
    return p.substr(sep + 1);
}

std::string dirname(const std::string& p) {
    size_t sep = p.find_last_of("\\/");
    if (sep == std::string::npos) return "";
    std::string head = p.substr(0, sep);
    size_t dl = driveLen(p);
    while (head.size() > dl) {
        char c = head.back();
        if (c != '\\' && c != '/') break;
        head.pop_back();
    }
    if (head.size() < dl) head = p.substr(0, dl);
    return head;
}

std::string extname(const std::string& p) {
    std::string b = basename(p);
    size_t dot = b.find_last_of('.');
    if (dot == std::string::npos) return "";
    if (dot + 1 >= b.size()) return ".";
    return b.substr(dot);
}

std::string normpath(const std::string& p) {
    if (p.empty()) return ".";
    std::string s;
    s.reserve(p.size());
    for (size_t i = 0; i < p.size(); ++i) s.push_back(p[i] == '/' ? '\\' : p[i]);

    bool unc = s.size() >= 2 && s[0] == '\\' && s[1] == '\\';
    std::string prefix;
    size_t start = 0;
    if (unc) {
        prefix = "\\\\";
        start = 2;
    } else if (s.size() >= 2 && s[1] == ':') {
        bool rooted = s.size() >= 3 && s[2] == '\\';
        prefix = std::string(1, s[0]) + ":" + (rooted ? "\\" : "");
        start = rooted ? 3 : 2;
    } else if (!s.empty() && s[0] == '\\') {
        prefix = "\\";
        start = 1;
    }

    std::vector<std::string> parts;
    std::string cur;
    for (size_t i = start; i <= s.size(); ++i) {
        char c = (i < s.size()) ? s[i] : '\\';
        if (c != '\\') {
            cur.push_back(c);
            continue;
        }
        if (cur.empty()) continue;
        if (cur == ".") {
            cur.clear();
        } else if (cur == "..") {
            if (!parts.empty() && parts.back() != "..")
                parts.pop_back();
            else if (prefix.empty())
                parts.push_back("..");
            cur.clear();
        } else {
            parts.push_back(cur);
            cur.clear();
        }
    }
    std::string out = prefix;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i) out.push_back('\\');
        out += parts[i];
    }
    if (out.empty()) out = ".";
    return out;
}

std::string abspath(const std::string& p) {
    std::string q = p;
    if (!isRooted(q)) q = join(currentDir(), q);
    return normpath(q);
}

std::string normcase(const std::string& p) {
    std::string s;
    s.reserve(p.size());
    for (size_t i = 0; i < p.size(); ++i) {
        char c = p[i];
        if (c == '/') c = '\\';
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        s.push_back(c);
    }
    return s;
}

std::string relpath(const std::string& p, const std::string& start) {
    std::string a = normpath(abspath(p));
    std::string b = normpath(abspath(start));
    if (a.size() >= 2 && b.size() >= 2 && a[1] == ':' && b[1] == ':' &&
        tolower(static_cast<unsigned char>(a[0])) != tolower(static_cast<unsigned char>(b[0])))
        return p;  // 跨盘符：Python 抛 ValueError，调用方按原路径处理
    struct Splitter {
        static std::vector<std::string> split(const std::string& s) {
            std::vector<std::string> v;
            std::string cur;
            size_t dl = 0;
            while (dl < s.size() && s[dl] != '\\' && s[dl] != '/') ++dl;
            if (dl < s.size() && (s[dl] == '\\' || s[dl] == '/')) ++dl;
            for (size_t i = dl; i < s.size(); ++i) {
                char c = s[i];
                if (c == '\\' || c == '/') {
                    if (!cur.empty()) {
                        v.push_back(cur);
                        cur.clear();
                    }
                } else {
                    cur.push_back(c);
                }
            }
            if (!cur.empty()) v.push_back(cur);
            return v;
        }
    };
    std::vector<std::string> pa = Splitter::split(a), pb = Splitter::split(b);
    size_t common = 0;
    while (common < pa.size() && common < pb.size() && normcase(pa[common]) == normcase(pb[common]))
        ++common;
    std::vector<std::string> outParts;
    for (size_t i = common; i < pb.size(); ++i) outParts.push_back("..");
    for (size_t i = common; i < pa.size(); ++i) outParts.push_back(pa[i]);
    if (outParts.empty()) return ".";
    return joinStrings(outParts, "\\");
}

std::string expanduser(const std::string& p) {
    if (p.empty() || p[0] != '~') return p;
    if (p.size() == 1 || p[1] == '\\' || p[1] == '/') return join(homeDir(), p.substr(1));
    return p;
}

std::string withName(const std::string& p, const std::string& newName) {
    std::string d = dirname(p);
    return d.empty() ? newName : join(d, newName);
}

std::string withSuffix(const std::string& p, const std::string& newSuffix) {
    std::string e = extname(p);
    return p.substr(0, p.size() - e.size()) + newSuffix;
}

std::string currentDir() {
    wchar_t buf[4096];
    DWORD n = ::GetCurrentDirectoryW(4096, buf);
    if (n == 0 || n > 4095) return ".";
    std::string s = utf16ToUtf8(std::wstring(buf, n));
    if (s.size() >= 2 && s[1] == ':') s[0] = static_cast<char>(toupper(s[0]));
    return s;
}

std::string executablePath() {
    std::wstring w(32768, 0);
    DWORD n = ::GetModuleFileNameW(nullptr, &w[0], static_cast<DWORD>(w.size()));
    if (n == 0 || n >= w.size()) return "";
    w.resize(n);
    return utf16ToUtf8(w);
}

std::string tempDir() {
    wchar_t buf[4096];
    DWORD n = ::GetTempPathW(4096, buf);
    if (n == 0 || n > 4095) return "C:\\Windows\\Temp";
    std::string s = utf16ToUtf8(std::wstring(buf, n));
    while (s.size() > 3 && (s.back() == '\\' || s.back() == '/')) s.pop_back();
    return s;
}

std::string homeDir() {
    std::string up = getEnv("USERPROFILE");
    if (!up.empty()) return up;
    std::string drv = getEnv("HOMEDRIVE"), hp = getEnv("HOMEPATH");
    if (!drv.empty() && !hp.empty()) return drv + hp;
    return "C:\\Users\\Default";
}

std::string getEnv(const char* name) {
    std::wstring w = utf8ToUtf16(name);
    DWORD need = ::GetEnvironmentVariableW(w.c_str(), nullptr, 0);
    if (need == 0) return "";
    std::wstring buf(need, 0);
    DWORD n = ::GetEnvironmentVariableW(w.c_str(), &buf[0], need);
    if (n == 0 || n >= need) return "";
    buf.resize(n);
    return utf16ToUtf8(buf);
}

}  // namespace path

// ---------------------------------------------------------------- 文件属性

bool isDirectory(const std::string& p) {
    std::wstring w = utf8ToUtf16(p);
    if (w.empty()) return false;
    DWORD a = ::GetFileAttributesW(w.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool isRegularFile(const std::string& p) {
    std::wstring w = utf8ToUtf16(p);
    if (w.empty()) return false;
    DWORD a = ::GetFileAttributesW(w.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool pathExists(const std::string& p) {
    std::wstring w = utf8ToUtf16(p);
    if (w.empty()) return false;
    return ::GetFileAttributesW(w.c_str()) != INVALID_FILE_ATTRIBUTES;
}

int64_t fileSize(const std::string& p) {
    WIN32_FILE_ATTRIBUTE_DATA d{};
    std::wstring w = utf8ToUtf16(p);
    if (w.empty() || !::GetFileAttributesExW(w.c_str(), GetFileExInfoStandard, &d)) return -1;
    LARGE_INTEGER li;
    li.HighPart = d.nFileSizeHigh;
    li.LowPart = d.nFileSizeLow;
    return static_cast<int64_t>(li.QuadPart);
}

bool isReparsePoint(DWORD attrs) { return (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0; }

bool lastWriteStamp(const std::string& p, uint64_t& out) {
    WIN32_FILE_ATTRIBUTE_DATA d{};
    std::wstring w = utf8ToUtf16(p);
    if (w.empty() || !::GetFileAttributesExW(w.c_str(), GetFileExInfoStandard, &d)) return false;
    ULARGE_INTEGER li;
    li.HighPart = d.ftLastWriteTime.dwHighDateTime;
    li.LowPart = d.ftLastWriteTime.dwLowDateTime;
    out = li.QuadPart;
    return true;
}

std::string osErrorMessage(DWORD e) {
    wchar_t* msg = nullptr;
    DWORD n = ::FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                   FORMAT_MESSAGE_IGNORE_INSERTS,
                               nullptr, e, 0, reinterpret_cast<LPWSTR>(&msg), 0, nullptr);
    std::string out;
    if (n && msg) {
        std::wstring w(msg, n);
        ::LocalFree(msg);
        while (!w.empty() && (w.back() == 13 || w.back() == 10 || w.back() == 46)) w.pop_back();
        out = utf16ToUtf8(w);
    }
    if (out.empty()) out = "Win32 error " + std::to_string(e);
    return out;
}

std::string lastOSErrorMessage() { return osErrorMessage(::GetLastError()); }

bool readWholeFile(const std::string& p, std::string& out, int64_t maxBytes) {
    out.clear();
    std::wstring w = utf8ToUtf16(p);
    if (w.empty()) return false;
    // 共享模式全开：对齐 Python open()，别的进程正在写也能读
    HANDLE h = ::CreateFileW(w.c_str(), GENERIC_READ,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
                             nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    int64_t cap = maxBytes < 0 ? INT64_MAX : maxBytes;
    std::string buf(1 << 20, 0);
    for (;;) {
        size_t want = buf.size();
        if (cap != INT64_MAX) {
            int64_t remain = cap - static_cast<int64_t>(out.size());
            if (remain <= 0) break;
            if (want > static_cast<size_t>(remain)) want = static_cast<size_t>(remain);
        }
        DWORD got = 0;
        if (!::ReadFile(h, &buf[0], static_cast<DWORD>(want), &got, nullptr) || got == 0) break;
        out.append(buf.data(), got);
        if (cap != INT64_MAX && static_cast<int64_t>(out.size()) >= cap) break;
    }
    ::CloseHandle(h);
    return true;
}

bool ensureDirectory(const std::string& p, std::string& error) {
    error.clear();
    if (p.empty()) return true;
    if (isDirectory(p)) return true;
    std::vector<std::wstring> chain;
    std::string acc;
    for (size_t k = 0; k < p.size(); ++k) {
        acc.push_back(p[k]);
        if (p[k] == '\\' || p[k] == '/') {
            std::string part = acc;
            while (part.size() > 1 && (part.back() == '\\' || part.back() == '/')) part.pop_back();
            bool driveRoot = part.size() == 3 && part[1] == ':';
            if (part.size() > 2 || driveRoot) chain.push_back(utf8ToUtf16(part));
        }
    }
    chain.push_back(utf8ToUtf16(p));
    for (const auto& c : chain) {
        if (::CreateDirectoryW(c.c_str(), nullptr)) continue;
        DWORD e = ::GetLastError();
        if (e == ERROR_ALREADY_EXISTS) continue;
        error = osErrorMessage(e);
    }
    return isDirectory(p);
}

bool writeFileText(const std::string& p, const std::string& data, std::string& error) {
    error.clear();
    std::string dir = path::dirname(p);
    if (!dir.empty() && !ensureDirectory(dir, error)) return false;
    // 对齐 Python：先写 name.tmp<pid>，再 os.replace 原子替换
    std::string tmp = p + ".tmp" + std::to_string(::GetCurrentProcessId());
    std::wstring w = utf8ToUtf16(tmp);
    HANDLE h = ::CreateFileW(w.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        error = osErrorMessage(::GetLastError());
        return false;
    }
    bool ok = true;
    size_t off = 0;
    while (off < data.size()) {
        size_t left = data.size() - off;
        DWORD chunk = static_cast<DWORD>(left > (1u << 20) ? (1u << 20) : left);
        DWORD written = 0;
        if (!::WriteFile(h, data.data() + off, chunk, &written, nullptr) || written != chunk) {
            ok = false;
            error = osErrorMessage(::GetLastError());
            break;
        }
        off += chunk;
    }
    ::FlushFileBuffers(h);
    ::CloseHandle(h);
    if (!ok) {
        ::DeleteFileW(w.c_str());
        return false;
    }
    std::wstring dst = utf8ToUtf16(p);
    ::DeleteFileW(dst.c_str());
    if (!::MoveFileExW(w.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        error = osErrorMessage(::GetLastError());
        ::DeleteFileW(w.c_str());
        return false;
    }
    return true;
}

bool removeFile(const std::string& p) {
    std::wstring w = utf8ToUtf16(p);
    if (w.empty()) return false;
    DWORD a = ::GetFileAttributesW(w.c_str());
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_READONLY))
        ::SetFileAttributesW(w.c_str(), a & ~FILE_ATTRIBUTE_READONLY);
    return ::DeleteFileW(w.c_str()) != FALSE;
}

bool renameFile(const std::string& from, const std::string& to) {
    std::wstring a = utf8ToUtf16(from), b = utf8ToUtf16(to);
    ::DeleteFileW(b.c_str());
    return ::MoveFileExW(a.c_str(), b.c_str(), MOVEFILE_REPLACE_EXISTING) != FALSE;
}

static void removeTreeW(const std::wstring& w) {
    WIN32_FIND_DATAW fd{};
    HANDLE h = ::FindFirstFileW((w + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            std::wstring name = fd.cFileName;
            if (name == L"." || name == L"..") continue;
            std::wstring child = w + L"\\" + name;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                removeTreeW(child);
            } else {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_READONLY)
                    ::SetFileAttributesW(child.c_str(),
                                         fd.dwFileAttributes & ~FILE_ATTRIBUTE_READONLY);
                ::DeleteFileW(child.c_str());
            }
        } while (::FindNextFileW(h, &fd));
        ::FindClose(h);
    }
    ::RemoveDirectoryW(w.c_str());
}

void removeTree(const std::string& p) {
    std::wstring w = utf8ToUtf16(p);
    if (!w.empty()) removeTreeW(w);
}

// ---------------------------------------------------------------- 进程

std::string quoteArgForCmdline(const std::string& arg) {
    if (arg.empty()) return "\"\"";
    bool need = false;
    for (size_t i = 0; i < arg.size(); ++i) {
        char c = arg[i];
        if (c == ' ' || c == 9 || c == '"' || c == 10 || c == 11 || c == 12) {
            need = true;
            break;
        }
    }
    if (!need) return arg;
    std::string out(1, '"');
    size_t backslashes = 0;
    for (size_t i = 0; i < arg.size(); ++i) {
        char c = arg[i];
        if (c == '\\') {
            ++backslashes;
            continue;
        }
        if (c == '"') {
            out.append(backslashes * 2 + 1, '\\');
            out.push_back('"');
        } else {
            out.append(backslashes, '\\');
            backslashes = 0;
            out.push_back(c);
        }
    }
    out.append(backslashes * 2, '\\');
    out.push_back('"');
    return out;
}

LaunchOutcome launchProcess(const std::vector<std::string>& argv, const std::string& cwd,
                            bool hideWindow) {
    LaunchOutcome res;
    if (argv.empty()) {
        res.error = "command line is empty";
        return res;
    }
    std::string cmd;
    for (size_t i = 0; i < argv.size(); ++i) {
        if (i) cmd.push_back(' ');
        cmd += quoteArgForCmdline(argv[i]);
    }
    std::vector<wchar_t> buf;
    std::wstring wcw = utf8ToUtf16(cmd);
    buf.assign(wcw.begin(), wcw.end());
    buf.push_back(0);
    res.commandLine = std::wstring(buf.begin(), buf.end() - 1);
    std::wstring wdir = cwd.empty() ? std::wstring() : utf8ToUtf16(cwd);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    // CREATE_NO_WINDOW 只对控制台程序有意义，而且 Win11 上会让记事本这类 GUI 启动器
    // 只起进程不出窗口——所以由调用方决定是否隐藏；.cmd 包装默认仍然隐藏黑框。
    DWORD flags = hideWindow ? CREATE_NO_WINDOW : 0;
    debugLog(std::string("launchProcess: hide=") + (hideWindow ? "1" : "0") + " flags=" +
             std::to_string(static_cast<long long>(flags)) + " cmd=" + utf16ToUtf8(buf.data()));
    BOOL ok = ::CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, flags,
                               nullptr, wdir.empty() ? nullptr : wdir.c_str(), &si, &pi);
    if (!ok) {
        res.error = osErrorMessage(::GetLastError());
        return res;
    }
    ::CloseHandle(pi.hThread);
    ::CloseHandle(pi.hProcess);
    res.ok = true;
    return res;
}

void debugLog(const std::string& line) {
    static bool enabled = !path::getEnv("SF_DEBUG").empty();
    if (!enabled) return;
    std::wstring w = utf8ToUtf16(path::join(path::tempDir(), "strfind-native.log"));
    HANDLE h = ::CreateFileW(w.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    ::SetFilePointer(h, 0, nullptr, FILE_END);
    std::string data = line;
    data.push_back(13);
    data.push_back(10);
    DWORD wr = 0;
    ::WriteFile(h, data.data(), static_cast<DWORD>(data.size()), &wr, nullptr);
    ::CloseHandle(h);
}

}  // namespace sf

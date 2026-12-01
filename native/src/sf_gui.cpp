// sf_gui.cpp —— 主窗口（Win32 原生实现，对应 strfind/ui/main_window.py）。
//
// 布局与 Tk 版一致：
//   第 1 行 目录 + 浏览… + 历史 ▾
//   第 2 行 字符串 + 区分大小写/全词/正则 + 上下 N 行预览 + 搜索(F5) + 停止
//   第 3 行 仅包含 / 排除文件 + 递归子目录 / 跳过二进制
//   中部    左：匹配的文件（文件 · 匹配数 · 命中行 · 所在目录）
//           右：上：匹配位置（行号 · 次数 · 行内容）  下：上下文预览
//   底部    状态栏（左：进度/结果 右：快捷键提示）
//
// 线程模型与 Python 相同：搜索在 std::thread 里跑，结果通过 PostMessage 送回 UI，
// UI 每次批量取一批插入列表，避免高频重绘卡顿。App 用引用计数保命：
// 窗口销毁时后台线程可能还在读文件，谁最后放下引用谁 delete。
#include "sf_gui_internal.h"

#include <commctrl.h>
#include <richedit.h>
#include <shlobj.h>

#include <algorithm>
#include <string>
#include <thread>
#include <vector>

#include "sf_cli.h"
#include "sf_i18n.h"
#include "sf_regex.h"
#include "sf_util.h"
#include "sf_version.h"

// must match IDI_APPICON in strfind.rc
#define IDI_APPICON 101

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")

// 让控件走 comctl32 v6 视觉样式（不启用会退回 Win95 观感）
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace sf {
namespace gui {
namespace {

const wchar_t kClass[] = L"StrFindMainWindow";
const wchar_t kSplitClass[] = L"StrFindSplitter";

#define WM_APP_SASH (WM_APP + 20)  // wParam=方向(0 竖 1 横) lParam=新位置(像素)

HINSTANCE g_instance = nullptr;
ATOM g_classAtom = 0;
bool g_richEditReady = false;

// ---------------------------------------------------------------- 小工具

std::wstring w(const std::string& s) { return utf8ToUtf16(s); }

HWND makeWindow(const wchar_t* cls, HWND parent, const std::string& text, DWORD style,
                HMENU id, HFONT font) {
    HWND h = ::CreateWindowExW(0, cls, w(text).c_str(), style | WS_CHILD, 0, 0, 0, 0, parent, id,
                               g_instance, nullptr);
    if (font) ::SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    return h;
}

void setStyleVisible(HWND h) {
    LONG s = ::GetWindowLongW(h, GWL_STYLE);
    ::SetWindowLongW(h, GWL_STYLE, s | WS_VISIBLE);
}

void move(HWND h, int x, int y, int cx, int cy) {
    if (h) ::MoveWindow(h, x, y, cx, cy, TRUE);
}

// Width of a translated string in the UI font.  Layout used to hard-code
// Chinese widths; English / Japanese / Korean are wider, so measure instead.
int textWidth(HFONT font, const char* utf8) {
    if (!font) return 0;
    HDC dc = ::GetDC(nullptr);
    if (!dc) return 0;
    HGDIOBJ old = ::SelectObject(dc, font);
    std::wstring u = w(utf8);
    SIZE sz{};
    ::GetTextExtentPoint32W(dc, u.c_str(), static_cast<int>(u.size()), &sz);
    ::SelectObject(dc, old);
    ::ReleaseDC(nullptr, dc);
    return sz.cx;
}

bool checkbox(HWND h) { return h && ::SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED; }

void setCheckbox(HWND h, bool v) {
    if (h) ::SendMessageW(h, BM_SETCHECK, v ? BST_CHECKED : BST_UNCHECKED, 0);
}

// spinCtx 现在是普通 edit（up-down 只是它的伙伴，UDS_SETBUDDYINT 会同步写文本），
// 所以取值一律读 edit 文本：用户手打的数字也生效。
int spinValue(HWND spin) {
    if (!spin) return 10;
    int64_t v = 10;
    if (!parseInt(widgetText(spin), v)) return 10;
    if (v < 0) return 0;
    if (v > 200) return 200;
    return static_cast<int>(v);
}

void setSpinValue(HWND spin, int v) {
    if (!spin) return;
    if (v < 0) v = 0;
    if (v > 200) v = 200;
    std::wstring t = utf8ToUtf16(fmtInt(v));
    ::SetWindowTextW(spin, t.c_str());
}

// 用 IFileDialog 选目录（比 SHBrowseForFolder 好用，支持粘贴路径）
bool pickFolder(HWND owner, std::string& out) {
    IFileOpenDialog* dlg = nullptr;
    HRESULT hr = ::CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&dlg));
    if (FAILED(hr) || !dlg) return false;
    bool ok = false;
    DWORD opts = 0;
    if (SUCCEEDED(dlg->GetOptions(&opts))) dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    dlg->SetTitle(i18n::trw("选择搜索目录").c_str());
    std::string initial = widgetText(::GetDlgItem(owner, IDC_ROOT));
    if (!initial.empty() && isDirectory(initial)) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(::SHCreateItemFromParsingName(w(initial).c_str(), nullptr,
                                                    IID_PPV_ARGS(&item)))) {
            dlg->SetFolder(item);
            item->Release();
        }
    }
    if (SUCCEEDED(dlg->Show(owner))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                out = path::normpath(utf16ToUtf8(path));
                ok = true;
                ::CoTaskMemFree(path);
            }
            item->Release();
        }
    }
    dlg->Release();
    return ok;
}

// ---------------------------------------------------------------- 布局

void layoutAll(App& app) {
    RECT rc{};
    ::GetClientRect(app.hwnd, &rc);
    const int W = rc.right, H = rc.bottom;
    const int m = 8, rowH = 24, gap = 6;

    int statusH = 22;
    if (app.status) {
        RECT sr{};
        ::GetWindowRect(app.status, &sr);
        statusH = sr.bottom - sr.top;
        if (statusH < 18) statusH = 22;
    }
    // The shortcut hint sits on its own thin row between the input rows and the
    // content.  It used to be drawn at contentTop - 20, which overlapped the
    // "include/exclude" row on every window size.
    const int hintH = 18;
    int topH = rowH * 3 + gap * 2 + 8 + hintH + 4;

    int contentTop = topH + 4;
    int contentH = H - statusH - contentTop - m;
    if (contentH < 60) contentH = 60;
    const int splitW = 6;

    int innerW = W - m * 2 - splitW;
    if (innerW < 120) innerW = 120;
    int leftW = static_cast<int>(innerW * app.fracV);
    if (leftW < 180) leftW = 180;
    if (leftW > innerW - 240) leftW = innerW - 240;
    int rightW = innerW - leftW;

    // 顶部三行。宽度按当前语言的实测文字宽度算，中文/英文/日文/韩文都能放下。
    int y = 6;
    int labelW = 52;
    labelW = (std::max)(labelW, textWidth(app.fontUI, i18n::tr("目录:")) + 12);
    labelW = (std::max)(labelW, textWidth(app.fontUI, i18n::tr("字符串:")) + 12);
    labelW = (std::max)(labelW, textWidth(app.fontUI, i18n::tr("仅包含:")) + 12);
    labelW = (std::max)(labelW, textWidth(app.fontUI, i18n::tr("排除文件:")) + 12);
    int btnW = 68, histW = 62;
    btnW = (std::max)(btnW, textWidth(app.fontUI, i18n::tr("浏览…")) + 24);
    histW = (std::max)(histW, textWidth(app.fontUI, i18n::tr("历史 ▾")) + 20);
    move(app.lblRoot, m, y + 4, labelW, 18);
    move(app.editRoot, m + labelW, y, W - m * 2 - labelW - btnW - histW - gap * 2, rowH);
    move(app.btnBrowse, W - m - btnW - histW - gap, y, btnW, rowH);
    move(app.btnHistory, W - m - histW, y, histW, rowH);

    y += rowH + gap;
    move(app.lblQuery, m, y + 4, labelW, 18);
    // 第二行右侧元素从右往左排，避免之前的"搜索按钮盖住停止按钮"
    const int spinW = 40, spinArrow = 22;
    const int stopW = (std::max)(56, textWidth(app.fontUI, i18n::tr("停止")) + 20);
    const int searchW = (std::max)(92, textWidth(app.fontUI, i18n::tr("搜索 (F5)")) + 20);
    const int ctxPreW = (std::max)(30, textWidth(app.fontUI, i18n::tr("上下")) + 10);
    const int ctxPostW = (std::max)(46, textWidth(app.fontUI, i18n::tr("行预览")) + 10);
    const int chkCaseW = (std::max)(92, textWidth(app.fontUI, i18n::tr("区分大小写")) + 24);
    const int chkWordW = (std::max)(58, textWidth(app.fontUI, i18n::tr("全词")) + 24);
    const int chkRegexW = (std::max)(58, textWidth(app.fontUI, i18n::tr("正则")) + 24);
    int xStop = W - m - stopW;
    int xSearch = xStop - gap - searchW;
    int xCtxPost = xSearch - gap * 2 - ctxPostW;
    int xSpin = xCtxPost - spinArrow - spinW;
    int xCtxPre = xSpin - gap - ctxPreW;
    int xRegex = xCtxPre - gap * 2 - chkRegexW;
    int xWord = xRegex - gap - chkWordW;
    int xCase = xWord - gap - chkCaseW;
    move(app.chkCase, xCase, y, chkCaseW, rowH);
    move(app.chkWord, xWord, y, chkWordW, rowH);
    move(app.chkRegex, xRegex, y, chkRegexW, rowH);
    move(app.lblCtxPre, xCtxPre, y + 4, ctxPreW, 18);
    move(app.spinCtx, xSpin, y + 2, spinW, rowH - 2);
    move(app.lblCtxPost, xCtxPost, y + 4, ctxPostW, 18);
    move(app.btnSearch, xSearch, y, searchW, rowH);
    move(app.btnStop, xStop, y, stopW, rowH);
    move(app.editQuery, m + labelW, y, xCase - gap - (m + labelW), rowH);

    y += rowH + gap;
    const int excLabelW = (std::max)(60, textWidth(app.fontUI, i18n::tr("排除文件:")) + 10);
    const int chkRecW = (std::max)(100, textWidth(app.fontUI, i18n::tr("递归子目录")) + 24);
    const int chkBinW = (std::max)(145, textWidth(app.fontUI, i18n::tr("跳过二进制")) + 24);
    const int rightReserve = chkRecW + chkBinW + gap * 2 + 8;
    int half = (W - m * 2 - labelW * 2 - rightReserve) / 2;
    if (half < 80) half = 80;
    move(app.lblInc, m, y + 4, labelW, 18);
    move(app.editInclude, m + labelW, y, half, rowH);
    move(app.lblExc, m + labelW + half + gap, y + 4, excLabelW, 18);
    move(app.editExclude, m + labelW + half + gap + excLabelW, y,
         W - (m + labelW + half + gap + excLabelW) - m - rightReserve, rowH);
    move(app.chkBin, W - m - chkBinW, y, chkBinW, rowH);
    move(app.chkRec, W - m - chkBinW - gap - chkRecW, y, chkRecW, rowH);

    y += rowH + gap;  // 提示行（在第三行之下、内容区之上）
    ::MoveWindow(app.status, 0, H - statusH, W, statusH, TRUE);

    // 中部
    int gy = contentTop;
    move(app.grpFiles, m, gy, leftW, contentH);
    int innerPad = 6;
    move(app.listFiles, m + innerPad, gy + 20, leftW - innerPad * 2, contentH - 26);
    move(app.splitterV, m + leftW, gy, splitW, contentH);

    int rx = m + leftW + splitW;
    int innerH = contentH - 26;
    int topSub = static_cast<int>(innerH * app.fracH);
    if (topSub < 60) topSub = 60;
    if (topSub > innerH - 100) topSub = innerH - 100;
    move(app.grpHits, rx, gy, rightW, topSub + 26);
    move(app.listHits, rx + innerPad, gy + 20, rightW - innerPad * 2, topSub);
    move(app.splitterH, rx, gy + topSub + 26, rightW, splitW);
    int pbTop = gy + topSub + 26 + splitW;
    int pbH = contentH - (topSub + 26 + splitW);
    move(app.grpPreview, rx, pbTop, rightW, pbH);
    move(app.lblPreviewHead, rx + innerPad, pbTop + 3, rightW - innerPad * 2, 18);
    move(app.preview, rx + innerPad, pbTop + 22, rightW - innerPad * 2 - 4, pbH - 28);
    if (app.lblHint) {
        // 快捷键提示：独占一行，右对齐，避免压在"仅包含/排除文件"上
        int hw = textWidth(app.fontSmall,
                           i18n::tr("右键命中文件 → 打开方式 | Enter 预览 | Ctrl+Enter 定位到行 | "
                                    "Ctrl+Shift+C 复制路径")) + 40;
        if (hw < 620) hw = 620;
        if (hw > W - m * 2) hw = W - m * 2;
        move(app.lblHint, W - m - hw, y, hw, hintH);
    }
}

}  // namespace

// ---------------------------------------------------------------- 对外小工具

std::string widgetText(HWND h) {
    if (!h) return std::string();
    int n = ::GetWindowTextLengthW(h);
    std::wstring buf(static_cast<size_t>(n + 1), 0);
    ::GetWindowTextW(h, &buf[0], n + 1);
    buf.resize(::wcslen(buf.c_str()));
    return utf16ToUtf8(buf);
}

void setWidgetText(HWND h, const std::string& utf8) {
    if (h) ::SetWindowTextW(h, w(utf8).c_str());
}

void appStatus(App& app, const std::string& text, bool error, bool warn) {
    app.statusText = text;
    app.statusIsError = error;
    (void)warn;
    if (app.status)
        ::SendMessageW(app.status, SB_SETTEXTW, 0, reinterpret_cast<LPARAM>(w(text).c_str()));
}

void appUpdateStatus(App& app) {
    if (app.running.load()) {
        if (app.hasStats) {
            std::string s = i18n::trf(
                "扫描中… {0} 个文件 · {1} 个匹配 · {2} 处 · {3} MB · {4}s",
                {fmtInt(app.stats.filesScanned), fmtInt(app.stats.filesMatched),
                 fmtInt(app.stats.occurrences), fmtFixed(app.stats.bytesRead / 1048576.0, 1),
                 fmtFixed(app.stats.elapsedS, 1)});
            if (!app.stats.errors.empty())
                s += i18n::trf(" · 警告 {0}",
                               {fmtInt(static_cast<int64_t>(app.stats.errors.size()))});
            appStatus(app, s);
        } else {
            appStatus(app, i18n::tr("准备中…"));
        }
        return;
    }
    if (app.hasStats) {
        std::string s = i18n::trf(
            "完成：{0} 个文件匹配 · {1} 处 · {2} 行 · 扫描 {3} 个文件 · {4}s",
            {fmtInt(app.stats.filesMatched), fmtInt(app.stats.occurrences),
             fmtInt(app.stats.matchedLines), fmtInt(app.stats.filesScanned),
             fmtFixed(app.stats.elapsedS, 2)});
        if (app.stats.skipped) s += i18n::trf(" · 跳过 {0}", {fmtInt(app.stats.skipped)});
        if (!app.stats.errors.empty())
            s += i18n::trf(" · 警告 {0}",
                           {fmtInt(static_cast<int64_t>(app.stats.errors.size()))});
        if (app.stats.cancelled) s += i18n::tr(" · 已停止");
        appStatus(app, s);
    }
}

void appCopyClipboard(HWND owner, const std::string& utf8) {
    if (utf8.empty()) return;
    if (!::OpenClipboard(owner)) return;
    ::EmptyClipboard();
    std::wstring u = utf8ToUtf16(utf8);
    size_t bytes = (u.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = ::GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem) {
        void* p = ::GlobalLock(mem);
        if (p) {
            memcpy(p, u.data(), bytes);
            ::GlobalUnlock(mem);
            if (!::SetClipboardData(CF_UNICODETEXT, mem)) ::GlobalFree(mem);
        }
    }
    ::CloseClipboard();
}

bool appCollectOptions(App& app, SearchOptions& out, std::wstring& errorTip) {
    std::string raw = trimAscii(widgetText(app.editRoot));
    while (!raw.empty() && raw.front() == '"') raw.erase(raw.begin());
    while (!raw.empty() && raw.back() == '"') raw.pop_back();
    if (raw.empty()) {
        errorTip = i18n::trw("请先选择搜索目录");
        return false;
    }
    std::string root = path::abspath(path::expanduser(raw));
    if (!isDirectory(root)) {
        errorTip = i18n::trfw("目录不存在：{0}", {root});
        return false;
    }
    out.root = root;
    out.query = widgetText(app.editQuery);
    if (out.query.empty()) {
        errorTip = i18n::trw("请输入要搜索的字符串");
        return false;
    }
    out.caseSensitive = checkbox(app.chkCase);
    out.wholeWord = checkbox(app.chkWord);
    out.useRegex = checkbox(app.chkRegex);
    int ctx = spinValue(app.spinCtx);
    if (ctx < 0) ctx = 0;
    if (ctx > 200) ctx = 200;
    out.contextBefore = ctx;
    out.contextAfter = ctx;
    out.includeGlobs = parseGlobList(widgetText(app.editInclude));
    out.excludeGlobs = parseGlobList(widgetText(app.editExclude));
    out.recursive = checkbox(app.chkRec);
    out.skipBinary = checkbox(app.chkBin);
    out.maxFileMb = 10.0;
    return true;
}

namespace {

void clearResults(App& app) {
    ::SendMessageW(app.listFiles, LVM_DELETEALLITEMS, 0, 0);
    ::SendMessageW(app.listHits, LVM_DELETEALLITEMS, 0, 0);
    app.hits.clear();
    app.rowPaths.clear();
    app.pathIndex.clear();
    app.currentFile.clear();
    app.currentLine = 0;
    app.hasStats = false;
    {
        std::lock_guard<std::mutex> g(app.mu);
        app.pending.clear();
        app.hasSnapshot = false;
        app.finished = false;
    }
    previewClear(app, L"");
    setWidgetText(app.lblPreviewHead, i18n::tr("选择一个匹配以查看上下文"));
}

void insertFileRow(App& app, size_t row) {
    const std::string& p = app.rowPaths[row];
    size_t idx = app.indexOf(p);
    if (idx == static_cast<size_t>(-1)) return;
    const FileHit& hit = app.hits[idx];
    std::wstring name = w(path::basename(p));
    std::wstring occ = w(fmtInt(hit.occurrences));
    std::wstring ln = w(fmtInt(hit.hitLines()));
    std::wstring dir = w(path::dirname(p));
    LVITEMW it{};
    it.mask = LVIF_TEXT | LVIF_PARAM;
    it.iItem = static_cast<int>(row);
    it.iSubItem = 0;
    it.lParam = static_cast<LPARAM>(row);
    it.pszText = &name[0];
    LRESULT added = ::SendMessageW(app.listFiles, LVM_INSERTITEMW, 0, reinterpret_cast<LPARAM>(&it));
    if (added < 0) return;
    LVITEMW sub{};
    sub.mask = LVIF_TEXT;
    sub.iItem = static_cast<int>(added);
    sub.iSubItem = 1;
    sub.pszText = &occ[0];
    ::SendMessageW(app.listFiles, LVM_SETITEMTEXTW, static_cast<WPARAM>(added),
                   reinterpret_cast<LPARAM>(&sub));
    sub.iSubItem = 2;
    sub.pszText = &ln[0];
    ::SendMessageW(app.listFiles, LVM_SETITEMTEXTW, static_cast<WPARAM>(added),
                   reinterpret_cast<LPARAM>(&sub));
    sub.iSubItem = 3;
    sub.pszText = &dir[0];
    ::SendMessageW(app.listFiles, LVM_SETITEMTEXTW, static_cast<WPARAM>(added),
                   reinterpret_cast<LPARAM>(&sub));
}

void rebuildFileList(App& app) {
    ::SendMessageW(app.listFiles, LVM_DELETEALLITEMS, 0, 0);
    for (size_t i = 0; i < app.rowPaths.size(); ++i) insertFileRow(app, i);
}

void sortFiles(App& app, int column, bool toggle) {
    if (column < 0) column = app.sortColumn;
    bool reverse;
    if (column == app.sortColumn) reverse = toggle ? !app.sortReverse : app.sortReverse;
    else reverse = (column == 1 || column == 2);
    app.sortColumn = column;
    app.sortReverse = reverse;
    std::vector<std::string> rows = app.rowPaths;
    std::stable_sort(rows.begin(), rows.end(), [&](const std::string& a, const std::string& b) {
        size_t ia = app.indexOf(a), ib = app.indexOf(b);
        if (ia == static_cast<size_t>(-1) || ib == static_cast<size_t>(-1)) return false;
        const FileHit& ha = app.hits[ia];
        const FileHit& hb = app.hits[ib];
        if (column == 1)
            return reverse ? ha.occurrences > hb.occurrences : ha.occurrences < hb.occurrences;
        if (column == 2)
            return reverse ? ha.hitLines() > hb.hitLines() : ha.hitLines() < hb.hitLines();
        std::string ka = utf8Lower(column == 3 ? path::dirname(a) : path::basename(a));
        std::string kb = utf8Lower(column == 3 ? path::dirname(b) : path::basename(b));
        return reverse ? ka > kb : ka < kb;
    });
    app.rowPaths = rows;
    rebuildFileList(app);
}

void fillHitList(App& app, const FileHit& hit) {
    ::SendMessageW(app.listHits, LVM_DELETEALLITEMS, 0, 0);
    for (size_t i = 0; i < hit.hits.size(); ++i) {
        const LineHit& lh = hit.hits[i];
        std::wstring no = w(fmtInt(lh.lineNo));
        std::wstring cnt = w(fmtInt(lh.count));
        std::wstring text = w(lh.excerpt);
        LVITEMW it{};
        it.mask = LVIF_TEXT;
        it.iItem = static_cast<int>(i);
        it.pszText = &no[0];
        LRESULT added = ::SendMessageW(app.listHits, LVM_INSERTITEMW, 0, reinterpret_cast<LPARAM>(&it));
        if (added < 0) continue;
        LVITEMW sub{};
        sub.mask = LVIF_TEXT;
        sub.iItem = static_cast<int>(added);
        sub.iSubItem = 1;
        sub.pszText = &cnt[0];
        ::SendMessageW(app.listHits, LVM_SETITEMTEXTW, static_cast<WPARAM>(added),
                       reinterpret_cast<LPARAM>(&sub));
        sub.iSubItem = 2;
        sub.pszText = &text[0];
        ::SendMessageW(app.listHits, LVM_SETITEMTEXTW, static_cast<WPARAM>(added),
                       reinterpret_cast<LPARAM>(&sub));
    }
    if (hit.truncatedHits) {
        std::wstring more = w(i18n::trf(
            "…  匹配过多，仅列出前 {0} 行（总计 {1} 处）",
            {fmtInt(static_cast<int64_t>(hit.hits.size())), fmtInt(hit.occurrences)}));
        LVITEMW it{};
        it.mask = LVIF_TEXT;
        it.iItem = static_cast<int>(hit.hits.size());
        it.pszText = &more[0];
        ::SendMessageW(app.listHits, LVM_INSERTITEMW, 0, reinterpret_cast<LPARAM>(&it));
    }
    setWidgetText(app.lblPreviewHead,
                  i18n::trf("{0}   匹配 {1} 处 / {2} 行   编码 {3}",
                            {path::basename(hit.path), fmtInt(hit.occurrences),
                             fmtInt(hit.hitLines()), hit.encoding}));
}

void showPreview(App& app, const std::string& path, long line) {
    if (path.empty() || line <= 0) return;
    app.currentFile = path;
    app.currentLine = line;
    int ctx = 10;
    SearchOptions opts;
    std::wstring tip;
    if (appCollectOptions(app, opts, tip)) ctx = opts.contextBefore;
    text::Window win =
        text::readWindow(path, static_cast<int>(line), ctx, ctx, nullptr, nullptr, &app.cache);
    size_t idx = app.indexOf(path);
    const FileHit* hit = idx == static_cast<size_t>(-1) ? nullptr : &app.hits[idx];
    previewRender(app, win, hit, app.lastMatcher, static_cast<int>(line));
}

void selectHitRow(App& app, LONG row) {
    LVITEMW sel{};
    sel.mask = LVIF_STATE;
    sel.state = LVIS_SELECTED | LVIS_FOCUSED;
    sel.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
    ::SendMessageW(app.listHits, LVM_SETITEMSTATE, static_cast<WPARAM>(row),
                   reinterpret_cast<LPARAM>(&sel));
    ::SendMessageW(app.listHits, LVM_ENSUREVISIBLE, static_cast<WPARAM>(row), FALSE);
}

void showFile(App& app, const std::string& path) {
    size_t idx = app.indexOf(path);
    if (idx == static_cast<size_t>(-1)) return;
    const FileHit& hit = app.hits[idx];
    app.currentFile = path;
    fillHitList(app, hit);
    if (hit.hits.empty()) {
        previewClear(app, L"");
        return;
    }
    selectHitRow(app, 0);
    showPreview(app, path, hit.hits[0].lineNo);
}

}  // namespace

// ---------------------------------------------------------------- 搜索

void appStartSearch(App& app) {
    if (app.running.load()) return;
    SearchOptions opts;
    std::wstring tip;
    if (!appCollectOptions(app, opts, tip)) {
        appStatus(app, utf16ToUtf8(tip), true);
        return;
    }
    SearchEngine engine;
    std::string error;
    if (!SearchEngine::create(opts, error, engine)) {
        const std::string kRegexPrefix = "正则表达式错误：";
        if (error.rfind(kRegexPrefix, 0) == 0) {
            const std::string detail = error.substr(kRegexPrefix.size());
            error = std::string(i18n::tr("正则表达式错误：")) + i18n::tr(detail.c_str());
        }
        appStatus(app, error, true);
        return;
    }

    app.config.addRecent("recent_dirs", opts.root);
    app.config.addRecent("recent_queries", opts.query, 15);
    std::vector<std::pair<std::string, json::Ptr> > upd;
    upd.push_back(std::make_pair("case_sensitive", json::Value::makeBool(opts.caseSensitive)));
    upd.push_back(std::make_pair("whole_word", json::Value::makeBool(opts.wholeWord)));
    upd.push_back(std::make_pair("use_regex", json::Value::makeBool(opts.useRegex)));
    upd.push_back(std::make_pair("context_before", json::Value::makeInt(opts.contextBefore)));
    upd.push_back(std::make_pair("context_after", json::Value::makeInt(opts.contextAfter)));
    upd.push_back(std::make_pair("include", json::Value::makeString(widgetText(app.editInclude))));
    upd.push_back(std::make_pair("exclude", json::Value::makeString(widgetText(app.editExclude))));
    upd.push_back(std::make_pair("recursive", json::Value::makeBool(opts.recursive)));
    upd.push_back(std::make_pair("skip_binary", json::Value::makeBool(opts.skipBinary)));
    app.config.updateOptions(upd);
    app.config.save();
    if (!app.config.fallbackNote().empty()) app.configNote = app.config.fallbackNote();

    clearResults(app);
    app.lastMatcher = engine.matcher();
    app.running = true;
    app.cancel = false;
    ::EnableWindow(app.btnSearch, FALSE);
    ::EnableWindow(app.btnStop, TRUE);
    setWidgetText(app.hwnd, i18n::trf("StrFind — 搜索 '{0}' @ {1}", {opts.query, opts.root}));
    appStatus(app, i18n::trf("正在搜索：{0} …", {opts.root}));

    App* pApp = &app;
    pApp->addRef();
    SearchEngine* eng = new SearchEngine();
    *eng = engine;
    // 与 Python 一样：worker 只写共享缓冲，UI 线程按批取走并插入列表
    std::thread([pApp, eng]() {
        size_t unflushed = 0;
        eng->search(
            [pApp, &unflushed](const FileHit& h) {
                bool flush = false;
                {
                    std::lock_guard<std::mutex> g(pApp->mu);
                    pApp->pending.push_back(h);
                    if (pApp->pending.size() >= 200) flush = true;
                }
                ++unflushed;
                if (flush) ::PostMessageW(pApp->hwnd, WM_APP_BATCH, 0, 0);
                else if (unflushed % 50 == 0) ::PostMessageW(pApp->hwnd, WM_APP_BATCH, 0, 0);
            },
            [pApp](const SearchStats& s) {
                {
                    std::lock_guard<std::mutex> g(pApp->mu);
                    pApp->snapshot = s;
                    pApp->hasSnapshot = true;
                }
                ::PostMessageW(pApp->hwnd, WM_APP_PROGRESS, 0, 0);
            },
            &pApp->cancel);
        ::PostMessageW(pApp->hwnd, WM_APP_DONE, 0, 0);
        delete eng;
        pApp->release();
    }).detach();
}

void appStopSearch(App& app) {
    if (app.running.load()) {
        app.cancel = true;
        appStatus(app, i18n::tr("正在停止…"));
    }
}

void appLoadAppsAsync(App& app) {
    App* pApp = &app;
    pApp->addRef();
    std::vector<AppSpec> user = app.config.userApps();
    std::thread([pApp, user]() {
        std::vector<AppSpec> apps;
        try {
            apps = detectApps(user);
        } catch (...) {
            apps = user;
        }
        {
            std::lock_guard<std::mutex> g(pApp->appsMu);
            pApp->pendingApps = apps;
        }
        if (!pApp->closing.load()) ::PostMessageW(pApp->hwnd, WM_APP_APPS_READY, 0, 0);
        pApp->release();
    }).detach();
}

// ================================================================ 控件创建
namespace {

#define WM_APP_START (WM_APP + 21)  // 启动命令行里带了 --query 时的延迟搜索
#define WM_APP_STOP (WM_APP + 22)
// 建窗收尾后再设焦点：在 WM_CREATE 里 SetFocus 时顶层窗口还没激活，
// 光标不会真的建起来（表现为"点查询框没光标，点到别的框再回来才有"）。
#define WM_APP_FOCUS_QUERY (WM_APP + 23)

enum LocalId {
    kIdUpDown = 9200,
    kIdSplitV = 9201,
    kIdSplitH = 9202,
    // 加速键（与控件 id 分开的区间，见 buildAccelTable）
    kAccelSearch = 9301,
    kAccelStop = 9302,
    kAccelBrowse = 9303,
    kAccelCopyPath = 9304,
    kAccelLocate = 9305,
    kAccelFocusQuery = 9306,
    // 关于窗口里的控件
    kIdAboutClose = 9401,
    kIdAboutImage = 9402,
};

WNDPROC g_editPrev = nullptr;
WNDPROC g_previewPrev = nullptr;

App* appOf(HWND hwnd) {
    if (!hwnd) return nullptr;
    return reinterpret_cast<App*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
}

// 子控件 → 主窗口的 App（主窗口的 GWLP_USERDATA 里存着 App*）
App* appOfChild(HWND child) {
    if (!child) return nullptr;
    HWND top = ::GetAncestor(child, GA_ROOT);
    return appOf(top);
}

// ---------------------------------------------------------------- 字体

// windowsx.h 里的 GET_X_LPARAM 等 helper：这里手写同名宏，免得在命名空间内 include。
#ifndef GET_X_LPARAM
#define GET_X_LPARAM(lp) (static_cast<int>(static_cast<short>(LOWORD(lp))))
#endif
#ifndef GET_Y_LPARAM
#define GET_Y_LPARAM(lp) (static_cast<int>(static_cast<short>(HIWORD(lp))))
#endif

// rpcndr.h 把 small 定义成 char，所以参数名一律避开 small。

bool fontExists(const wchar_t* name) {
    HDC dc = ::GetDC(nullptr);
    if (!dc) return true;  // 拿不到 DC 就别折腾，直接用首选名
    HFONT probe = ::CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                                DEFAULT_PITCH | FF_DONTCARE, name);
    bool ok = false;
    if (probe) {
        HFONT old = static_cast<HFONT>(::SelectObject(dc, probe));
        wchar_t face[80] = {0};
        if (::GetTextFaceW(dc, 79, face)) ok = (::lstrcmpiW(face, name) == 0);
        ::SelectObject(dc, old);
        ::DeleteObject(probe);
    }
    ::ReleaseDC(nullptr, dc);
    return ok;
}

const wchar_t* uiFace() {
    static const wchar_t* face =
        fontExists(L"Microsoft YaHei UI") ? L"Microsoft YaHei UI" : L"Segoe UI";
    return face;
}

const wchar_t* monoFace() {
    static const wchar_t* face = fontExists(L"Cascadia Mono") ? L"Cascadia Mono" : L"Consolas";
    return face;
}

HFONT makeFont(const wchar_t* face, int heightPx, int weight) {
    return ::CreateFontW(-heightPx, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                         DEFAULT_PITCH | FF_DONTCARE, face);
}

void buildFonts(App& app) {
    int dpiY = 96;
    HDC dc = ::GetDC(nullptr);
    if (dc) {
        int v = ::GetDeviceCaps(dc, LOGPIXELSY);
        if (v > 0) dpiY = v;
        ::ReleaseDC(nullptr, dc);
    }
    app.fontUI = makeFont(uiFace(), 13, FW_NORMAL);
    app.fontSmall = makeFont(uiFace(), 12, FW_NORMAL);
    app.fontBold = makeFont(uiFace(), 13, FW_BOLD);
    app.fontMono = makeFont(monoFace(), MulDiv(11, dpiY, 72), FW_NORMAL);  // 11pt
}

// ---------------------------------------------------------------- 控件小工厂

HWND mkStatic(App& a, const char* text, bool smallFont = false, bool boldFont = false) {
    return makeWindow(L"STATIC", a.hwnd, text, WS_VISIBLE | SS_LEFT | SS_NOPREFIX, nullptr,
                      boldFont ? a.fontBold : (smallFont ? a.fontSmall : a.fontUI));
}

HWND mkButton(App& a, const char* text, int id) {
    return makeWindow(L"BUTTON", a.hwnd, text, WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP,
                      reinterpret_cast<HMENU>(static_cast<intptr_t>(id)), a.fontUI);
}

HWND mkCheck(App& a, const char* text, int id) {
    return makeWindow(L"BUTTON", a.hwnd, text, WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
                      reinterpret_cast<HMENU>(static_cast<intptr_t>(id)), a.fontUI);
}

HWND mkEdit(App& a, const char* text, int id, DWORD extra = 0) {
    return makeWindow(L"EDIT", a.hwnd, text,
                      WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP | extra,
                      reinterpret_cast<HMENU>(static_cast<intptr_t>(id)), a.fontUI);
}

HWND mkGroup(App& a, const char* text) {
    return makeWindow(L"BUTTON", a.hwnd, text, WS_VISIBLE | BS_GROUPBOX, nullptr, a.fontSmall);
}

struct Col {
    const char* title;
    int width;
    bool rightAlign;
};

void addColumns(HWND list, const Col* cols, int n) {
    for (int i = 0; i < n; ++i) {
        std::wstring t = w(cols[i].title);
        // 必须用 LVCOLUMNW：LVITEMW 与它的字段排布不同，
        // 拿 LVITEMW 去发 LVM_INSERTCOLUMNW 会把 pszText 读成野指针，表头就是乱码/方框。
        LVCOLUMNW lc;
        memset(&lc, 0, sizeof(lc));
        lc.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT | LVCF_SUBITEM;
        lc.pszText = &t[0];
        lc.cchTextMax = static_cast<int>(t.size());
        lc.cx = static_cast<int>(cols[i].width);
        lc.fmt = cols[i].rightAlign ? LVCFMT_RIGHT : LVCFMT_LEFT;
        lc.iSubItem = i;
        ::SendMessageW(list, LVM_INSERTCOLUMNW, static_cast<WPARAM>(i),
                       reinterpret_cast<LPARAM>(&lc));
    }
}

HWND mkList(App& app, int id, const Col* cols, int n) {
    HWND h = makeWindow(WC_LISTVIEWW, app.hwnd, "",
                        WS_VISIBLE | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS |
                            WS_TABSTOP,
                        reinterpret_cast<HMENU>(static_cast<intptr_t>(id)), app.fontUI);
    ::SendMessageW(h, LVM_SETEXTENDEDLISTVIEWSTYLE, 0,
                   static_cast<LPARAM>(LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER));
    ::SendMessageW(h, LVM_SETTEXTCOLOR, 0, color::kText);
    addColumns(h, cols, n);
    ::SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&app));
    return h;
}

// editQuery / editRoot 上的 Enter = 开始搜索（Tk 里是 <Return> 绑定）
LRESULT CALLBACK editEnterProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_KEYDOWN && wp == VK_RETURN) {
        App* a = appOfChild(h);
        if (a && !a->closing.load()) {
            appStartSearch(*a);
            return 0;
        }
    }
    return ::CallWindowProcW(g_editPrev, h, msg, wp, lp);
}

// 预览区：只读，但程序要能整段替换文本（RichEdit 在 ES_READONLY 下会拒绝
// EM_SETTEXTEX），所以换文本时临时解除只读，换完再戴回去。
LRESULT CALLBACK previewProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == EM_SETTEXTEX || msg == WM_SETTEXT) {
        bool ro = (::GetWindowLongW(h, GWL_STYLE) & ES_READONLY) != 0;
        if (ro) ::SendMessageW(h, EM_SETREADONLY, FALSE, 0);
        LRESULT r = ::CallWindowProcW(g_previewPrev, h, msg, wp, lp);
        if (ro) ::SendMessageW(h, EM_SETREADONLY, TRUE, 0);
        return r;
    }
    if (msg == WM_PASTE || msg == WM_CLEAR || msg == WM_UNDO || msg == WM_CUT) return 0;
    if (msg == WM_CHAR) {
        // 只放行 Ctrl+A / Ctrl+C 这类不改动内容的按键
        if (wp != 1 && wp != 3) return 0;
    }
    if (msg == WM_RBUTTONUP) {
        // 右键交给主窗口的 WM_CONTEXTMENU，这里不弹富文本自带的菜单
        ::SendMessageW(::GetAncestor(h, GA_ROOT), WM_CONTEXTMENU, reinterpret_cast<WPARAM>(h),
                       ::GetMessagePos());
        return 0;
    }
    return ::CallWindowProcW(g_previewPrev, h, msg, wp, lp);
}

HWND mkPreview(App& app) {
    HWND h = makeWindow(MSFTEDIT_CLASS, app.hwnd, "",
                        WS_VISIBLE | WS_BORDER | ES_MULTILINE | ES_AUTOVSCROLL | ES_AUTOHSCROLL |
                            WS_VSCROLL | WS_HSCROLL | WS_TABSTOP,
                        reinterpret_cast<HMENU>(static_cast<intptr_t>(IDC_PREVIEW)),
                        app.fontMono);
    if (!h) return nullptr;
    ::SendMessageW(h, EM_SETBKGNDCOLOR, 0, static_cast<LPARAM>(color::kCodeBg));
    CHARFORMAT2W cf;
    memset(&cf, 0, sizeof(cf));
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_FACE | CFM_SIZE | CFM_COLOR | CFM_BACKCOLOR;
    cf.yHeight = 11 * 1440 / 72;
    ::lstrcpyW(cf.szFaceName, monoFace());
    cf.crTextColor = color::kCodeCtx;
    cf.crBackColor = color::kCodeBg;
    ::SendMessageW(h, EM_SETCHARFORMAT, SCF_ALL, reinterpret_cast<LPARAM>(&cf));
    ::SendMessageW(h, EM_SETBKGNDCOLOR, 0, static_cast<LPARAM>(color::kCodeBg));
    ::SendMessageW(h, EM_SETREADONLY, TRUE, 0);
    ::SendMessageW(h, EM_SETEVENTMASK, 0, ENM_SELCHANGE);
    ::SendMessageW(h, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(6, 6));
    if (!g_previewPrev) g_previewPrev = reinterpret_cast<WNDPROC>(::SetWindowLongPtrW(
        h, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(previewProc)));
    return h;
}

// 分隔条：kSplitClass 的窗口过程见 splitWndProc，这里只负责创建。
HWND mkSplitter(App& app, int id) {
    HWND h = ::CreateWindowExW(0, kSplitClass, L"", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, app.hwnd,
                               reinterpret_cast<HMENU>(static_cast<intptr_t>(id)), g_instance,
                               &app);
    return h;
}

}  // namespace

namespace {

void createControls(App& app) {
    HWND parent = app.hwnd;
    buildFonts(app);

    // ---- 第 1 行：目录 ----
    app.lblRoot = mkStatic(app, i18n::tr("目录:"));
    app.editRoot = mkEdit(app, "", IDC_ROOT);
    app.btnBrowse = mkButton(app, i18n::tr("浏览…"), IDC_BROWSE);
    app.btnHistory = mkButton(app, i18n::tr("历史 ▾"), IDC_HISTORY);

    // ---- 第 2 行：字符串 + 选项 + 搜索 ----
    app.lblQuery = mkStatic(app, i18n::tr("字符串:"));
    app.editQuery = mkEdit(app, "", IDC_QUERY);
    app.chkCase = mkCheck(app, i18n::tr("区分大小写"), IDC_CASE);
    app.chkWord = mkCheck(app, i18n::tr("全词"), IDC_WORD);
    app.chkRegex = mkCheck(app, i18n::tr("正则"), IDC_REGEX);
    app.lblCtxPre = mkStatic(app, i18n::tr("上下"));
    app.spinCtx = mkEdit(app, "10", IDC_CTXSPIN, ES_NUMBER | ES_CENTER);
    app.lblCtxPost = mkStatic(app, i18n::tr("行预览"));
    app.btnSearch = mkButton(app, i18n::tr("搜索 (F5)"), IDC_SEARCH);
    app.btnStop = mkButton(app, i18n::tr("停止"), IDC_STOP);
    ::EnableWindow(app.btnStop, FALSE);

    // ---- 第 3 行：过滤器 ----
    app.lblInc = mkStatic(app, i18n::tr("仅包含:"));
    app.editInclude = mkEdit(app, "", IDC_INCLUDE);
    app.lblExc = mkStatic(app, i18n::tr("排除文件:"));
    app.editExclude = mkEdit(app, "", IDC_EXCLUDE);
    app.chkRec = mkCheck(app, i18n::tr("递归子目录"), IDC_RECURSIVE);
    app.chkBin = mkCheck(app, i18n::tr("跳过二进制"), IDC_SKIPBIN);

    // ---- 中部三块 ----
    app.grpFiles = mkGroup(app, i18n::tr("匹配的文件"));
    const Col fileCols[] = {{i18n::tr("文件"), 260, false},
                            {i18n::tr("匹配数"), 70, true},
                            {i18n::tr("命中行"), 70, true},
                            {i18n::tr("所在目录"), 220, false}};
    app.listFiles = mkList(app, IDC_LIST_FILES, fileCols, 4);

    app.grpHits = mkGroup(app, i18n::tr("匹配位置（双击打开 / 右键更多）"));
    const Col hitCols[] = {{i18n::tr("行号"), 68, true},
                          {i18n::tr("次数"), 56, true},
                          {i18n::tr("行内容"), 700, false}};
    app.listHits = mkList(app, IDC_LIST_HITS, hitCols, 3);

    app.grpPreview = mkGroup(app, i18n::tr("上下文预览"));
    app.lblPreviewHead = mkStatic(app, i18n::tr("选择一个匹配以查看上下文"), true);
    app.preview = mkPreview(app);

    // ---- 分隔条 ----
    app.splitterV = mkSplitter(app, kIdSplitV);
    app.splitterH = mkSplitter(app, kIdSplitH);

    // ---- 状态栏 + 右下提示 ----
    app.status = makeWindow(STATUSCLASSNAMEW, parent, "", WS_VISIBLE,
                            reinterpret_cast<HMENU>(static_cast<intptr_t>(IDC_STATUS)),
                            app.fontUI);
    app.lblHint = mkStatic(app, i18n::tr(
        "右键命中文件 → 打开方式 | Enter 预览 | Ctrl+Enter 定位到行 | Ctrl+Shift+C 复制路径"), true);

    // ---- 上下文行数的 up-down（伙伴是 spinCtx 文本框）----
    app.spinUpDown =
        makeWindow(UPDOWN_CLASSW, parent, "",
                   WS_VISIBLE | UDS_SETBUDDYINT | UDS_ALIGNRIGHT | UDS_ARROWKEYS | UDS_WRAP |
                       UDS_NOTHOUSANDS | WS_BORDER,
                   reinterpret_cast<HMENU>(static_cast<intptr_t>(kIdUpDown)), nullptr);
    if (app.spinUpDown) {
        ::SendMessageW(app.spinUpDown, UDM_SETBUDDY,
                       reinterpret_cast<WPARAM>(app.spinCtx), 0);
        ::SendMessageW(app.spinUpDown, UDM_SETRANGE32, 0, 200);
    }

    // ---- 子类化：Enter 搜索 / 预览只读 ----
    if (!g_editPrev) {
        g_editPrev = reinterpret_cast<WNDPROC>(::SetWindowLongPtrW(
            app.editQuery, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(editEnterProc)));
    }
    ::SetWindowLongPtrW(app.editRoot, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_editPrev));
    // 上面那行把 editRoot 也接到同一个过程上：两处 Enter 都要搜索，且 g_editPrev
    // 已经是"真正的 EDIT 过程"，两个 edit 共用一个原过程指针没问题。

    // ---- 初值：勾选 + 配置回读 ----
    json::Ptr opt = app.config.options();
    bool bCase = false, bWord = false, bRegex = false, bRec = true, bBin = true;
    int ctx = 10;
    std::string inc, exc;
    if (opt) {
        json::Ptr v;
        v = opt->get("case_sensitive");
        if (v && v->isBool()) bCase = v->boolean;
        v = opt->get("whole_word");
        if (v && v->isBool()) bWord = v->boolean;
        v = opt->get("use_regex");
        if (v && v->isBool()) bRegex = v->boolean;
        v = opt->get("recursive");
        if (v && v->isBool()) bRec = v->boolean;
        v = opt->get("skip_binary");
        if (v && v->isBool()) bBin = v->boolean;
        v = opt->get("context_before");
        if (v && v->isNumber()) ctx = static_cast<int>(v->i);
        v = opt->get("include");
        if (v && v->isString()) inc = v->s;
        v = opt->get("exclude");
        if (v && v->isString()) exc = v->s;
    }
    setCheckbox(app.chkCase, bCase);
    setCheckbox(app.chkWord, bWord);
    setCheckbox(app.chkRegex, bRegex);
    setCheckbox(app.chkRec, bRec);
    setCheckbox(app.chkBin, bBin);
    setWidgetText(app.editInclude, inc);
    setWidgetText(app.editExclude, exc);
    if (ctx < 0) ctx = 0;
    if (ctx > 200) ctx = 200;
    setSpinValue(app.spinCtx, ctx);
    if (app.spinUpDown) ::SendMessageW(app.spinUpDown, UDM_SETPOS32, 0, static_cast<LPARAM>(ctx));

    std::vector<std::string> dirs = app.config.recent("recent_dirs");
    std::string root = dirs.empty() ? path::currentDir() : dirs[0];
    setWidgetText(app.editRoot, root);

    int cap = app.config.cacheCapacity();
    if (cap < 1) cap = 1;
    app.cache = text::TextCache(cap);

    // 配置写不进默认位置时，提示优先占用右侧提示区（对应 Tk 的 _note_config）
    if (app.configNote.empty()) {
        if (!app.config.fallbackNote().empty()) app.configNote = app.config.fallbackNote();
        else if (!app.config.saveError().empty()) app.configNote = app.config.saveError();
    }

    app.statusText = i18n::tr("就绪");
    appStatus(app, app.statusText);
    // 焦点不在这里设：WM_CREATE 时顶层窗口还没激活，光标建不起来。
    // 由 runGui 在 ShowWindow 之后投递 WM_APP_FOCUS_QUERY。
}

// up-down 的伙伴由 layoutAll 移动，这里把 up-down 贴到文本框右端
void layoutSpin(App& app) {
    if (!app.spinUpDown || !app.spinCtx) return;
    RECT rc{};
    ::GetWindowRect(app.spinCtx, &rc);
    POINT tl = {rc.left, rc.top}, br = {rc.right, rc.bottom};
    ::ScreenToClient(app.hwnd, &tl);
    ::ScreenToClient(app.hwnd, &br);
    const int udW = 13;
    ::MoveWindow(app.spinUpDown, br.x - udW + 1, tl.y, udW, br.y - tl.y, TRUE);
}

}  // namespace

// ================================================================ 菜单 / 提示 / 分栏

namespace {

const char kActionLocate[] = "locate";

// ---- 最近目录：菜单条子菜单与"历史 ▾"按钮共用同一套 id ----

void fillRecentMenu(App& app, HMENU menu) {
    if (!menu) return;
    for (;;) {
        if (!::DeleteMenu(menu, 0, MF_BYPOSITION)) break;
    }
    std::vector<std::string> dirs = app.config.recent("recent_dirs");
    if (dirs.empty()) {
        ::InsertMenuW(menu, static_cast<UINT>(-1), MF_BYPOSITION | MF_STRING | MF_GRAYED,
                      static_cast<UINT_PTR>(IDM_FILE_RECENT),
                      i18n::trw("（暂无历史目录）").c_str());
        return;
    }
    size_t n = dirs.size() < 10 ? dirs.size() : 10;
    for (size_t i = 0; i < n; ++i) {
        std::wstring t = w(dirs[i]);
        ::InsertMenuW(menu, static_cast<UINT>(-1), MF_BYPOSITION | MF_STRING,
                      static_cast<UINT_PTR>(IDM_FILE_RECENT + static_cast<UINT>(i)), t.c_str());
    }
    ::InsertMenuW(menu, static_cast<UINT>(-1), MF_BYPOSITION | MF_SEPARATOR, 0, nullptr);
    ::InsertMenuW(menu, static_cast<UINT>(-1), MF_BYPOSITION | MF_STRING,
                  static_cast<UINT_PTR>(IDM_FILE_RECENT_CLEAR), i18n::trw("清空历史").c_str());
}

void pickRecentDir(App& app, const std::string& dir) {
    setWidgetText(app.editRoot, dir);
    appStartSearch(app);
}

// 菜单条与按钮两条路都走这里；id 是 IDM_FILE_RECENT+i 或 IDM_FILE_RECENT_CLEAR
void handleRecentCommand(App& app, int id) {
    if (id == IDM_FILE_RECENT_CLEAR) {
        app.config.setRecent("recent_dirs", json::Value::makeArray());
        app.config.save();
        if (app.menuRecent) fillRecentMenu(app, app.menuRecent);
        appStatus(app, i18n::tr("已清空历史目录"));
        return;
    }
    size_t i = static_cast<size_t>(id - IDM_FILE_RECENT);
    std::vector<std::string> dirs = app.config.recent("recent_dirs");
    if (i >= dirs.size()) return;
    pickRecentDir(app, dirs[i]);
}

void popupRecentMenu(App& app) {
    if (!app.btnHistory) return;
    HMENU menu = ::CreatePopupMenu();
    fillRecentMenu(app, menu);
    RECT rc{};
    ::GetWindowRect(app.btnHistory, &rc);
    int chosen = ::TrackPopupMenu(menu, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD | TPM_NONOTIFY,
                                  rc.left, rc.bottom, 0, app.hwnd, nullptr);
    ::DestroyMenu(menu);
    if (chosen > 0) handleRecentCommand(app, chosen);
}

void buildMenu(App& app) {
    if (app.menuBar) {
        ::SetMenu(app.hwnd, nullptr);
        ::DestroyMenu(app.menuBar);
        app.menuBar = nullptr;
        app.menuRecent = nullptr;
        app.menuLang = nullptr;
    }

    HMENU bar = ::CreateMenu();
    HMENU file = ::CreatePopupMenu();
    ::InsertMenuW(file, static_cast<UINT>(-1), MF_BYPOSITION | MF_STRING,
                  static_cast<UINT_PTR>(IDM_FILE_BROWSE), i18n::trw("选择目录…\tCtrl+O").c_str());
    app.menuRecent = ::CreatePopupMenu();
    ::InsertMenuW(file, static_cast<UINT>(-1), MF_BYPOSITION | MF_POPUP,
                  reinterpret_cast<UINT_PTR>(app.menuRecent), i18n::trw("最近目录").c_str());
    ::InsertMenuW(file, static_cast<UINT>(-1), MF_BYPOSITION | MF_SEPARATOR, 0, nullptr);
    ::InsertMenuW(file, static_cast<UINT>(-1), MF_BYPOSITION | MF_STRING,
                  static_cast<UINT_PTR>(IDM_FILE_COPY_PATH),
                  i18n::trw("复制当前文件路径\tCtrl+Shift+C").c_str());
    ::InsertMenuW(file, static_cast<UINT>(-1), MF_BYPOSITION | MF_STRING,
                  static_cast<UINT_PTR>(IDM_FILE_EXIT), i18n::trw("退出\tAlt+F4").c_str());
    ::InsertMenuW(bar, static_cast<UINT>(-1), MF_BYPOSITION | MF_POPUP,
                  reinterpret_cast<UINT_PTR>(file), i18n::trw("文件").c_str());

    HMENU lang = ::CreatePopupMenu();
    const i18n::Language kLangs[] = {i18n::Language::ZhCN, i18n::Language::En,
                                     i18n::Language::Ja, i18n::Language::Ko,
                                     i18n::Language::ZhTW};
    int currentLang = 0;
    for (int i = 0; i < 5; ++i) {
        ::InsertMenuW(lang, static_cast<UINT>(-1), MF_BYPOSITION | MF_STRING,
                      static_cast<UINT_PTR>(IDM_HELP_LANG_BASE + i),
                      i18n::nativeName(kLangs[i]));
        if (i18n::current() == kLangs[i]) currentLang = i;
    }
    ::CheckMenuRadioItem(lang, 0, 4, static_cast<UINT>(currentLang), MF_BYPOSITION);

    HMENU help = ::CreatePopupMenu();
    ::InsertMenuW(help, static_cast<UINT>(-1), MF_BYPOSITION | MF_STRING,
                  static_cast<UINT_PTR>(IDM_HELP_USING), i18n::trw("使用说明").c_str());
    ::InsertMenuW(help, static_cast<UINT>(-1), MF_BYPOSITION | MF_STRING,
                  static_cast<UINT_PTR>(IDM_HELP_ABOUT), i18n::trw("关于 StrFind").c_str());
    ::InsertMenuW(help, static_cast<UINT>(-1), MF_BYPOSITION | MF_SEPARATOR, 0, nullptr);
    ::InsertMenuW(help, static_cast<UINT>(-1), MF_BYPOSITION | MF_POPUP,
                  reinterpret_cast<UINT_PTR>(lang), i18n::trw("语言").c_str());
    ::InsertMenuW(bar, static_cast<UINT>(-1), MF_BYPOSITION | MF_POPUP,
                  reinterpret_cast<UINT_PTR>(help), i18n::trw("帮助").c_str());

    ::SetMenu(app.hwnd, bar);
    app.menuBar = bar;
    app.menuLang = lang;
    fillRecentMenu(app, app.menuRecent);
}

// ---- 右侧提示区（对应 Tk 的 hint_label / _set_app_hint）----

void updateHint(App& app) {
    if (!app.lblHint) return;
    std::string text = i18n::tr(
        "右键命中文件 → 打开方式 | Enter 预览 | Ctrl+Enter 定位到行 | Ctrl+Shift+C 复制路径");
    if (app.appsReady)
        text += i18n::trf("   ·  已发现 {0} 个可用打开方式",
                          {fmtInt(static_cast<int64_t>(app.apps.size()))});
    if (!app.configNote.empty()) text = app.configNote;  // 配置写不进去更要紧
    setWidgetText(app.lblHint, text);
}

void setColumnText(HWND list, int index, const char* text) {
    if (!list) return;
    std::wstring u = w(text);
    LVCOLUMNW col{};
    col.mask = LVCF_TEXT;
    col.pszText = u.data();
    col.cchTextMax = static_cast<int>(u.size());
    ::SendMessageW(list, LVM_SETCOLUMNW, static_cast<WPARAM>(index),
                   reinterpret_cast<LPARAM>(&col));
}

// Re-apply every translatable control/menu/header after a language switch.
void retranslate(App& app) {
    if (!app.hwnd) return;
    setWidgetText(app.lblRoot, i18n::tr("目录:"));
    setWidgetText(app.btnBrowse, i18n::tr("浏览…"));
    setWidgetText(app.btnHistory, i18n::tr("历史 ▾"));
    setWidgetText(app.lblQuery, i18n::tr("字符串:"));
    setWidgetText(app.chkCase, i18n::tr("区分大小写"));
    setWidgetText(app.chkWord, i18n::tr("全词"));
    setWidgetText(app.chkRegex, i18n::tr("正则"));
    setWidgetText(app.lblCtxPre, i18n::tr("上下"));
    setWidgetText(app.lblCtxPost, i18n::tr("行预览"));
    setWidgetText(app.btnSearch, i18n::tr("搜索 (F5)"));
    setWidgetText(app.btnStop, i18n::tr("停止"));
    setWidgetText(app.lblInc, i18n::tr("仅包含:"));
    setWidgetText(app.lblExc, i18n::tr("排除文件:"));
    setWidgetText(app.chkRec, i18n::tr("递归子目录"));
    setWidgetText(app.chkBin, i18n::tr("跳过二进制"));
    setWidgetText(app.grpFiles, i18n::tr("匹配的文件"));
    setWidgetText(app.grpHits, i18n::tr("匹配位置（双击打开 / 右键更多）"));
    setWidgetText(app.grpPreview, i18n::tr("上下文预览"));

    setColumnText(app.listFiles, 0, i18n::tr("文件"));
    setColumnText(app.listFiles, 1, i18n::tr("匹配数"));
    setColumnText(app.listFiles, 2, i18n::tr("命中行"));
    setColumnText(app.listFiles, 3, i18n::tr("所在目录"));
    setColumnText(app.listHits, 0, i18n::tr("行号"));
    setColumnText(app.listHits, 1, i18n::tr("次数"));
    setColumnText(app.listHits, 2, i18n::tr("行内容"));

    buildMenu(app);
    updateHint(app);

    if (app.running.load()) {
        appUpdateStatus(app);
        setWidgetText(app.hwnd, i18n::trf("StrFind — 搜索 '{0}' @ {1}",
                                          {widgetText(app.editQuery), widgetText(app.editRoot)}));
    } else if (app.hasStats) {
        appUpdateStatus(app);
        setWidgetText(app.hwnd, i18n::trf("StrFind — {0} 个文件 / {1} 处匹配",
                                          {fmtInt(app.stats.filesMatched),
                                           fmtInt(app.stats.occurrences)}));
    } else {
        appStatus(app, i18n::tr("就绪"));
        setWidgetText(app.hwnd, i18n::tr("StrFind 字符串查找"));
    }

    if (!app.currentFile.empty()) {
        showFile(app, app.currentFile);
    } else {
        setWidgetText(app.lblPreviewHead, i18n::tr("选择一个匹配以查看上下文"));
        previewClear(app, L"");
    }
    layoutAll(app);
    layoutSpin(app);
}

// ---- 结果搬运（BATCH / PROGRESS / DONE 都会调，幂等）----

void drainPending(App& app) {
    std::vector<FileHit> batch;
    {
        std::lock_guard<std::mutex> g(app.mu);
        batch.swap(app.pending);
    }
    if (batch.empty() || !app.listFiles) return;
    ::SendMessageW(app.listFiles, WM_SETREDRAW, FALSE, 0);
    for (size_t i = 0; i < batch.size(); ++i) {
        const FileHit& hit = batch[i];
        if (app.indexOf(hit.path) != static_cast<size_t>(-1)) continue;
        app.pathIndex.push_back(std::make_pair(hit.path, app.hits.size()));
        app.hits.push_back(hit);
        app.rowPaths.push_back(hit.path);
        insertFileRow(app, app.rowPaths.size() - 1);
    }
    ::SendMessageW(app.listFiles, WM_SETREDRAW, TRUE, 0);
    ::InvalidateRect(app.listFiles, nullptr, TRUE);
}

// ---- 分隔条 ----

void applySash(App& app, int dir, int px) {
    RECT rc{};
    ::GetClientRect(app.hwnd, &rc);
    if (dir == 0) {
        int innerW = rc.right - 8 * 2 - 6;
        if (innerW < 120) innerW = 120;
        float f = static_cast<float>(px - 8) / static_cast<float>(innerW);
        if (f < 0.15f) f = 0.15f;
        if (f > 0.85f) f = 0.85f;
        app.fracV = f;
    } else {
        int statusH = 22;
        if (app.status) {
            RECT sr{};
            ::GetWindowRect(app.status, &sr);
            statusH = sr.bottom - sr.top;
            if (statusH < 18) statusH = 22;
        }
        const int contentTop = 24 * 3 + 6 * 2 + 8 + 18 + 4 + 4;  // 与 layoutAll 一致（含提示行）
        int contentH = rc.bottom - statusH - contentTop - 8;
        if (contentH < 60) contentH = 60;
        int innerH = contentH - 26;
        if (innerH < 160) innerH = 160;
        float f = static_cast<float>(px - contentTop - 26) / static_cast<float>(innerH);
        if (f < 0.10f) f = 0.10f;
        if (f > 0.80f) f = 0.80f;
        app.fracH = f;
    }
    layoutAll(app);
    layoutSpin(app);
}

// ---- 列表通用小工具 ----

std::wstring listItemText(HWND list, LONG row, int sub) {
    std::wstring buf(2048, 0);
    LVITEMW it;
    memset(&it, 0, sizeof(it));
    it.mask = LVIF_TEXT;
    it.iItem = row;
    it.iSubItem = sub;
    it.pszText = &buf[0];
    it.cchTextMax = 2047;
    LRESULT n = ::SendMessageW(list, LVM_GETITEMTEXTW, static_cast<WPARAM>(row),
                               reinterpret_cast<LPARAM>(&it));
    if (n <= 0) buf.clear();
    else buf.resize(static_cast<size_t>(n));
    return buf;
}

LONG listRowAt(HWND list, POINT clientPt) {
    LVHITTESTINFO hi;
    memset(&hi, 0, sizeof(hi));
    hi.pt = clientPt;
    LRESULT r = ::SendMessageW(list, LVM_SUBITEMHITTEST, 0, reinterpret_cast<LPARAM>(&hi));
    if (r < 0) return -1;
    return hi.iItem;
}

void selectListRow(HWND list, LONG row) {
    LVITEMW sel;
    memset(&sel, 0, sizeof(sel));
    sel.mask = LVIF_STATE;
    sel.state = LVIS_SELECTED | LVIS_FOCUSED;
    sel.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
    ::SendMessageW(list, LVM_SETITEMSTATE, static_cast<WPARAM>(row),
                   reinterpret_cast<LPARAM>(&sel));
    ::SendMessageW(list, LVM_ENSUREVISIBLE, static_cast<WPARAM>(row), FALSE);
}

LONG listSelectedRow(HWND list) {
    return static_cast<LONG>(::SendMessageW(list, LVM_GETNEXTITEM, static_cast<WPARAM>(-1),
                                            static_cast<LPARAM>(LVNI_SELECTED)));
}

std::string fileAtRow(App& app, LONG row) {
    if (row < 0 || static_cast<size_t>(row) >= app.rowPaths.size()) return std::string();
    return app.rowPaths[static_cast<size_t>(row)];
}

// 命中列表第 0 列就是行号，直接读回来最省事（"…匹配过多"那行读不出数字→0）
long hitLineAtRow(App& app, LONG row) {
    if (row < 0) return 0;
    int64_t v = 0;
    if (!parseInt(utf16ToUtf8(listItemText(app.listHits, row, 0)), v)) return 0;
    if (v <= 0 || v > 2147483647LL) return 0;
    return static_cast<long>(v);
}

long selectedHitLine(App& app) {
    LONG row = listSelectedRow(app.listHits);
    long line = hitLineAtRow(app, row);
    if (line <= 0) line = app.currentLine;
    return line;
}

// 预览区字符下标 → 文件行号（previewMap 按字符下标升序）
long previewLineAt(App& app, LONG charIdx) {
    long best = 0;
    for (size_t i = 0; i < app.previewMap.size(); ++i) {
        if (app.previewMap[i].first <= charIdx) best = app.previewMap[i].second;
        else break;
    }
    if (best <= 0 && !app.previewMap.empty()) best = app.previewMap[0].second;
    return best;
}

// ---- 动作 ----

void doBrowse(App& app) {
    std::string dir;
    if (!pickFolder(app.hwnd, dir)) return;
    setWidgetText(app.editRoot, dir);
    app.config.addRecent("recent_dirs", dir);
    app.config.save();
    if (!app.config.fallbackNote().empty()) {
        app.configNote = app.config.fallbackNote();
        updateHint(app);
    }
    ::SetFocus(app.editQuery);
}

void doCopyPath(App& app) {
    if (app.currentFile.empty()) {
        appStatus(app, i18n::tr("没有选中文件"), false, true);
        return;
    }
    appCopyClipboard(app.hwnd, app.currentFile);
    appStatus(app, i18n::trf("已复制文件路径（{0} 字符）",
                             {fmtInt(static_cast<int64_t>(app.currentFile.size()))}));
}

void doLocate(App& app) {
    MenuAction a;
    a.action = kActionLocate;
    a.label = i18n::tr("打开并定位到行");
    a.payloadInt = static_cast<int>(app.currentLine);
    menuRunAction(app, a);
}

// ---- 自绘列表行：选中行用主题选中色，其余交给控件默认绘制 ----

// 单元格矩形：LVM_GETSUBITEMRECT 约定"入参 top=子项序号，left=LVIR_*"。
// **top=0 是个例外：它返回整行矩形**，直接拿去画第 0 列会把行号画到整行最右边，
// 所以第 0 列一律按列宽累加；其余列失败（或返回的宽度明显不对）时也退化成累加。
bool subitemRect(HWND list, LONG row, int nCols, int col, const RECT& rowRect, RECT& out) {
    if (col > 0) {
        out = rowRect;
        out.top = col;
        out.left = LVIR_BOUNDS;
        if (::SendMessageW(list, LVM_GETSUBITEMRECT, static_cast<WPARAM>(row),
                           reinterpret_cast<LPARAM>(&out)) &&
            out.right > out.left && out.bottom > out.top)
            return true;
    }
    out = rowRect;
    int x = rowRect.left;
    for (int c = 0; c <= col && c < nCols; ++c) {
        LVCOLUMNW lc;
        memset(&lc, 0, sizeof(lc));
        lc.mask = LVCF_WIDTH;
        ::SendMessageW(list, LVM_GETCOLUMNW, static_cast<WPARAM>(c),
                       reinterpret_cast<LPARAM>(&lc));
        int right = x + (lc.cx > 0 ? lc.cx : 80);
        if (c == col) {
            out.left = x;
            out.right = right;
        }
        x = right;
    }
    if (out.right > rowRect.right) out.right = rowRect.right;
    return out.right > out.left;
}

LONG listCustomDraw(App& app, HWND list, int nCols, LPNMLVCUSTOMDRAW cd) {
    switch (cd->nmcd.dwDrawStage) {
        case CDDS_PREPAINT:
            return CDRF_NOTIFYITEMDRAW;
        case CDDS_ITEMPREPAINT:
            break;
        default:
            return CDRF_DODEFAULT;
    }
    LONG row = static_cast<LONG>(cd->nmcd.dwItemSpec);
    UINT st = static_cast<UINT>(::SendMessageW(list, LVM_GETITEMSTATE,
                                               static_cast<WPARAM>(row),
                                               static_cast<LPARAM>(LVIS_SELECTED)));
    if ((st & LVIS_SELECTED) == 0) return CDRF_DODEFAULT;

    HDC dc = cd->nmcd.hdc;
    RECT rc = cd->nmcd.rc;
    RECT cl{};
    ::GetClientRect(list, &cl);
    if (rc.right < cl.right) rc.right = cl.right;  // FULLROWSELECT 也照样铺满
    HBRUSH bg = ::CreateSolidBrush(color::kTreeSel);
    ::FillRect(dc, &rc, bg);
    ::DeleteObject(bg);

    HFONT old = nullptr;
    if (app.fontUI) old = static_cast<HFONT>(::SelectObject(dc, app.fontUI));
    UINT prev = ::SetBkMode(dc, TRANSPARENT);
    ::SetTextColor(dc, color::kText);
    for (int c = 0; c < nCols; ++c) {
        std::wstring txt = listItemText(list, row, c);
        if (txt.empty()) continue;
        RECT cell;
        if (!subitemRect(list, row, nCols, c, rc, cell)) break;
        cell.left += 4;
        cell.right -= 3;
        if (cell.right <= cell.left) continue;
        UINT fmt = DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS;
        bool numeric = (nCols == 4) ? (c == 1 || c == 2) : (c == 0 || c == 1);
        fmt |= numeric ? DT_RIGHT : DT_LEFT;
        ::DrawTextW(dc, txt.c_str(), -1, &cell, fmt);
    }
    ::SetBkMode(dc, prev);
    if (old) ::SelectObject(dc, old);
    return CDRF_SKIPDEFAULT;
}

void showFileRow(App& app, LONG row) {
    std::string path = fileAtRow(app, row);
    if (path.empty()) return;
    showFile(app, path);
}

}  // namespace

// ================================================================ 分隔条窗口过程

namespace {

struct SplitState {
    App* app;
};

LRESULT CALLBACK splitWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    SplitState* st = reinterpret_cast<SplitState*>(::GetWindowLongPtrW(h, GWLP_USERDATA));
    switch (msg) {
        case WM_NCCREATE: {
            CREATESTRUCTW* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SplitState* s = new SplitState;
            s->app = reinterpret_cast<App*>(cs ? cs->lpCreateParams : nullptr);
            ::SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(s));
            break;
        }
        case WM_NCDESTROY: {
            if (st) {
                delete st;
                ::SetWindowLongPtrW(h, GWLP_USERDATA, 0);
            }
            break;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = ::BeginPaint(h, &ps);
            RECT rc{};
            ::GetClientRect(h, &rc);
            HBRUSH br = ::CreateSolidBrush(color::kBg);
            ::FillRect(dc, &rc, br);
            ::DeleteObject(br);
            HPEN pen = ::CreatePen(PS_SOLID, 1, color::kBorder);
            HPEN old = static_cast<HPEN>(::SelectObject(dc, pen));
            int cx = (rc.left + rc.right) / 2;
            int cy = (rc.top + rc.bottom) / 2;
            LONG_PTR id = ::GetWindowLongPtrW(h, GWLP_ID);
            if (id == kIdSplitV) {  // 竖条：中间两条短横线（左右拖）
                ::MoveToEx(dc, cx - 2, cy - 5, nullptr);
                ::LineTo(dc, cx + 2, cy - 5);
                ::MoveToEx(dc, cx - 2, cy + 4, nullptr);
                ::LineTo(dc, cx + 2, cy + 4);
            } else {  // 横条：中间两条短竖线（上下拖）
                ::MoveToEx(dc, cx - 5, cy - 2, nullptr);
                ::LineTo(dc, cx - 5, cy + 2);
                ::MoveToEx(dc, cx + 4, cy - 2, nullptr);
                ::LineTo(dc, cx + 4, cy + 2);
            }
            ::SelectObject(dc, old);
            ::DeleteObject(pen);
            ::EndPaint(h, &ps);
            return 0;
        }
        case WM_SETCURSOR: {
            LONG_PTR id = ::GetWindowLongPtrW(h, GWLP_ID);
            HCURSOR c = ::LoadCursorW(nullptr, id == kIdSplitV ? IDC_SIZEWE : IDC_SIZENS);
            if (c) ::SetCursor(c);
            return TRUE;
        }
        case WM_LBUTTONDOWN:
            ::SetCapture(h);
            return 0;
        case WM_LBUTTONUP:
            if (::GetCapture() == h) ::ReleaseCapture();
            return 0;
        case WM_MOUSEMOVE: {
            if ((wp & MK_LBUTTON) == 0 || !st || !st->app || !st->app->hwnd) break;
            LONG_PTR id = ::GetWindowLongPtrW(h, GWLP_ID);
            int dir = (id == kIdSplitV) ? 0 : 1;
            POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ::ClientToScreen(h, &pt);
            HWND parent = ::GetParent(h);
            if (!parent) return 0;
            ::ScreenToClient(parent, &pt);
            ::PostMessageW(parent, WM_APP_SASH, static_cast<WPARAM>(dir),
                           static_cast<LPARAM>(dir == 0 ? pt.x : pt.y));
            return 0;
        }
        default:
            break;
    }
    return ::DefWindowProcW(h, msg, wp, lp);
}

// ================================================================ 通知与右键

void selectHitRowByLine(App& app, long line) {
    if (!app.listHits || line <= 0) return;
    LONG n = static_cast<LONG>(::SendMessageW(app.listHits, LVM_GETITEMCOUNT, 0, 0));
    for (LONG r = 0; r < n; ++r) {
        if (hitLineAtRow(app, r) == line) {
            selectListRow(app.listHits, r);
            return;
        }
    }
}

long firstHitLine(App& app, const std::string& path) {
    size_t idx = app.indexOf(path);
    if (idx == static_cast<size_t>(-1)) return 0;
    const FileHit& hit = app.hits[idx];
    return hit.hits.empty() ? 0 : static_cast<long>(hit.hits[0].lineNo);
}

LRESULT handleListNotify(App& app, LPNMHDR nm) {
    const bool files = (nm->idFrom == static_cast<UINT>(IDC_LIST_FILES));
    HWND list = files ? app.listFiles : app.listHits;
    if (!list) return 0;

    switch (nm->code) {
        case NM_CUSTOMDRAW:
            return listCustomDraw(app, list, files ? 4 : 3,
                                  reinterpret_cast<LPNMLVCUSTOMDRAW>(nm));
        case LVN_COLUMNCLICK:
            if (files) sortFiles(app, reinterpret_cast<LPNMLISTVIEW>(nm)->iSubItem, true);
            return 0;
        case LVN_ITEMCHANGED: {
            if (!files) return 0;  // 命中列表的选择变化统一在 NM_CLICK / LVN_KEYDOWN 里处理
            LPNMLISTVIEW lv = reinterpret_cast<LPNMLISTVIEW>(nm);
            if ((lv->uNewState & LVIS_SELECTED) && !(lv->uOldState & LVIS_SELECTED))
                showFileRow(app, lv->iItem);
            return 0;
        }
        case NM_CLICK: {
            LONG mp = ::GetMessagePos();
            POINT pt = {GET_X_LPARAM(mp), GET_Y_LPARAM(mp)};
            ::ScreenToClient(list, &pt);
            LONG row = listRowAt(list, pt);
            if (row < 0) return 0;
            if (files) {
                showFileRow(app, row);
            } else {
                long line = hitLineAtRow(app, row);
                if (line > 0) {
                    selectListRow(list, row);
                    showPreview(app, app.currentFile, line);
                }
            }
            return 0;
        }
        case NM_DBLCLK:
            menuOpenWithLastApp(app);
            return 0;
        case LVN_KEYDOWN: {
            LPNMLVKEYDOWN k = reinterpret_cast<LPNMLVKEYDOWN>(nm);
            bool ctrl = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
            if (k->wVKey == VK_RETURN) {
                if (ctrl) {
                    doLocate(app);
                } else if (files) {
                    LONG row = listSelectedRow(app.listFiles);
                    std::string path = fileAtRow(app, row);
                    if (!path.empty() && path != app.currentFile) showFile(app, path);
                    menuOpenWithLastApp(app);
                } else {
                    long line = selectedHitLine(app);
                    if (line > 0) showPreview(app, app.currentFile, line);
                }
                return 0;
            }
            break;
        }
        case NM_RCLICK: {
            LONG mp = ::GetMessagePos();
            POINT sp = {GET_X_LPARAM(mp), GET_Y_LPARAM(mp)};
            POINT cpt = sp;
            ::ScreenToClient(list, &cpt);
            LONG row = listRowAt(list, cpt);
            std::string path = app.currentFile;
            long line = app.currentLine;
            if (files) {
                if (row >= 0) {
                    selectListRow(list, row);
                    path = fileAtRow(app, row);
                    if (path != app.currentFile) showFile(app, path);
                    line = firstHitLine(app, path);
                }
            } else if (row >= 0) {
                long ln = hitLineAtRow(app, row);
                if (ln > 0) {
                    selectListRow(list, row);
                    line = ln;
                    app.currentLine = ln;
                    showPreview(app, app.currentFile, ln);
                }
            }
            // Do not show the menu here: ListView also sends WM_CONTEXTMENU after
            // this notification. Showing both makes the popup appear twice.
            // WM_CONTEXTMENU below owns the popup; this branch only updates the row.
            return 0;
        }
        default:
            break;
    }
    return 0;
}

// ================================================================ 主窗口过程

void readWindowGeometry(const Config& cfg, int& w, int& h, LONG& x, LONG& y, bool& maximized) {
    w = 1280;
    h = 800;
    x = CW_USEDEFAULT;
    y = CW_USEDEFAULT;
    maximized = false;
    json::Ptr win = cfg.window();
    if (!win) return;
    json::Ptr v;
    v = win->get("width");
    if (v && v->isNumber() && v->i >= 300) w = static_cast<int>(v->i);
    v = win->get("height");
    if (v && v->isNumber() && v->i >= 300) h = static_cast<int>(v->i);
    v = win->get("maximized");
    if (v && v->isBool()) maximized = v->boolean;
    json::Ptr px = win->get("x"), py = win->get("y");
    if (px && py && px->isNumber() && py->isNumber()) {
        // 上次可能保存在已经拔掉的副屏上：落在任何监视器范围内才用
        RECT rc{static_cast<LONG>(px->i), static_cast<LONG>(py->i),
                static_cast<LONG>(px->i) + w, static_cast<LONG>(py->i) + h};
        HMONITOR mon = ::MonitorFromRect(&rc, MONITOR_DEFAULTTONULL);
        if (mon) {
            x = static_cast<LONG>(px->i);
            y = static_cast<LONG>(py->i);
        }
    }
}

void saveGeometry(App& app, HWND hwnd) {
    int w = 1280, h = 800;
    LONG x = 0, y = 0;
    bool maximized = false;
    WINDOWPLACEMENT place;
    memset(&place, 0, sizeof(place));
    place.length = sizeof(place);
    if (::GetWindowPlacement(hwnd, &place)) {
        const RECT& rc = place.rcNormalPosition;
        w = rc.right - rc.left;
        h = rc.bottom - rc.top;
        x = rc.left;
        y = rc.top;
        maximized = (place.showCmd == SW_SHOWMAXIMIZED);
    } else {
        RECT rc{};
        ::GetWindowRect(hwnd, &rc);
        w = rc.right - rc.left;
        h = rc.bottom - rc.top;
        x = rc.left;
        y = rc.top;
        maximized = ::IsZoomed(hwnd) != FALSE;
    }
    std::vector<std::pair<std::string, json::Ptr> > kv;
    kv.push_back(std::make_pair("width", json::Value::makeInt(w)));
    kv.push_back(std::make_pair("height", json::Value::makeInt(h)));
    kv.push_back(std::make_pair("x", json::Value::makeInt(x)));
    kv.push_back(std::make_pair("y", json::Value::makeInt(y)));
    kv.push_back(std::make_pair("maximized", json::Value::makeBool(maximized)));
    // 分栏比例：Config 的 window 骨架里没有这两个键，setWindow 会原样丢掉（存不下就算了）
    kv.push_back(std::make_pair("frac_v", json::Value::makeDouble(app.fracV)));
    kv.push_back(std::make_pair("frac_h", json::Value::makeDouble(app.fracH)));
    app.config.setWindow(kv);
    app.config.save();
}

void finishSearch(App& app) {
    app.running = false;
    if (app.btnSearch) ::EnableWindow(app.btnSearch, TRUE);
    if (app.btnStop) ::EnableWindow(app.btnStop, FALSE);
    drainPending(app);  // 收尾：把 worker 最后攒下的一批捞干净
    if (app.rowPaths.size() > 1) sortFiles(app, app.sortColumn, false);
    app.sortPending = false;
    appUpdateStatus(app);
    if (!app.hasStats) return;
    setWidgetText(app.hwnd, i18n::trf("StrFind — {0} 个文件 / {1} 处匹配",
                                 {fmtInt(app.stats.filesMatched), fmtInt(app.stats.occurrences)}));
    if (app.stats.filesMatched == 0)
        appStatus(app,
                  i18n::trf("未找到匹配（已扫描 {0} 个文件）",
                            {fmtInt(app.stats.filesScanned)}),
                  false, true);
}

LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        CREATESTRUCTW* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        if (cs && cs->lpCreateParams)
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                                reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return ::DefWindowProcW(hwnd, msg, wp, lp);
    }
    App* pa = appOf(hwnd);
    if (!pa) return ::DefWindowProcW(hwnd, msg, wp, lp);
    App& app = *pa;

    switch (msg) {
        case WM_CREATE: {
            app.hwnd = hwnd;
            app.addRef();  // 窗口这一份引用，WM_DESTROY 交回
            createControls(app);
            buildMenu(app);
            layoutAll(app);
            layoutSpin(app);
            if (!app.probe) {
                appLoadAppsAsync(app);
                if (app.configNote.empty() && !app.config.loadError().empty()) {
                    app.configNote = app.config.loadError();
                    updateHint(app);
                }
            }
            return 0;
        }
        case WM_SIZE: {
            if (app.hwnd != hwnd) app.hwnd = hwnd;
            layoutAll(app);
            layoutSpin(app);
            return 0;
        }
        case WM_GETMINMAXINFO: {
            MINMAXINFO* mmi = reinterpret_cast<MINMAXINFO*>(lp);
            mmi->ptMinTrackSize.x = 960;  // 960 is the real minimum once labels are translated
            mmi->ptMinTrackSize.y = 520;
            return 0;
        }
        case WM_INITMENUPOPUP: {
            HMENU popped = reinterpret_cast<HMENU>(wp);
            if (app.menuRecent && popped == app.menuRecent) fillRecentMenu(app, app.menuRecent);
            return 0;
        }
        case WM_MEASUREITEM: {
            MEASUREITEMSTRUCT* mis = reinterpret_cast<MEASUREITEMSTRUCT*>(lp);
            if (mis && mis->itemID >= static_cast<UINT>(IDM_CTX_BASE)) {
                menuMeasureItem(mis);
                return TRUE;
            }
            break;
        }
        case WM_DRAWITEM: {
            DRAWITEMSTRUCT* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
            if (dis && dis->itemID >= static_cast<UINT>(IDM_CTX_BASE)) {
                menuDrawItem(dis);
                return TRUE;
            }
            break;
        }
        case WM_COMMAND: {
            const int id = static_cast<int>(LOWORD(wp));
            switch (id) {
                case IDC_BROWSE:
                case IDM_FILE_BROWSE:
                case kAccelBrowse:
                    doBrowse(app);
                    return 0;
                case IDC_HISTORY:
                    popupRecentMenu(app);
                    return 0;
                case IDC_SEARCH:
                case kAccelSearch:
                    appStartSearch(app);
                    return 0;
                case IDC_STOP:
                case kAccelStop:
                    appStopSearch(app);
                    return 0;
                case kAccelLocate:
                    doLocate(app);
                    return 0;
                case kAccelCopyPath: {
                    HWND focus = ::GetFocus();
                    if (focus == app.preview) previewCopySelection(app);
                    else doCopyPath(app);
                    return 0;
                }
                case kAccelFocusQuery:
                    ::SetFocus(app.editQuery);
                    return 0;
                case IDM_FILE_COPY_PATH:
                    doCopyPath(app);
                    return 0;
                case IDM_FILE_EXIT:
                    ::DestroyWindow(hwnd);
                    return 0;
                case IDM_HELP_USING:
                    appShowHelp(app);
                    return 0;
                case IDM_HELP_ABOUT:
                    appShowAbout(app);
                    return 0;
                default:
                    if (id >= IDM_HELP_LANG_BASE && id <= IDM_HELP_LANG_BASE + 4) {
                        const i18n::Language langs[] = {
                            i18n::Language::ZhCN, i18n::Language::En, i18n::Language::Ja,
                            i18n::Language::Ko, i18n::Language::ZhTW};
                        i18n::setLanguage(langs[id - IDM_HELP_LANG_BASE]);
                        app.config.setLanguage(i18n::code(i18n::current()));
                        app.config.save();
                        retranslate(app);
                    } else if (id >= IDM_FILE_RECENT && id < IDM_FILE_RECENT_CLEAR) {
                        handleRecentCommand(app, id);
                    } else if (id == IDM_FILE_RECENT_CLEAR) {
                        handleRecentCommand(app, id);
                    }
                    break;  // 复选框等控件的 BN_/EN_ 通知：状态本身就是要读的，无需动作
            }
            return 0;
        }
        case WM_NOTIFY: {
            LPNMHDR nm = reinterpret_cast<LPNMHDR>(lp);
            if (nm && (nm->idFrom == static_cast<UINT>(IDC_LIST_FILES) ||
                       nm->idFrom == static_cast<UINT>(IDC_LIST_HITS)))
                return handleListNotify(app, nm);
            break;
        }
        case WM_CONTEXTMENU: {
            HWND target = reinterpret_cast<HWND>(wp);
            POINT sp = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            if (lp == static_cast<LPARAM>(-1) || !target) {  // 键盘 Menu 键
                RECT tr{};
                ::GetWindowRect(target ? target : hwnd, &tr);
                sp.x = tr.left + 12;
                sp.y = tr.top + 24;
            }
            std::string path = app.currentFile;
            long line = app.currentLine;
            if (target == app.listFiles) {
                POINT cpt = sp;
                ::ScreenToClient(app.listFiles, &cpt);
                LONG row = listRowAt(app.listFiles, cpt);
                if (row >= 0) {
                    selectListRow(app.listFiles, row);
                    path = fileAtRow(app, row);
                    if (path != app.currentFile) showFile(app, path);
                    line = firstHitLine(app, path);
                }
            } else if (target == app.listHits) {
                POINT cpt = sp;
                ::ScreenToClient(app.listHits, &cpt);
                LONG row = listRowAt(app.listHits, cpt);
                if (row >= 0) {
                    long ln = hitLineAtRow(app, row);
                    if (ln > 0) {
                        selectListRow(app.listHits, row);
                        line = ln;
                        app.currentLine = ln;
                    }
                }
            } else if (target == app.preview) {
                POINT cpt = sp;
                ::ScreenToClient(app.preview, &cpt);
                DWORD got = static_cast<DWORD>(::SendMessageW(
                    app.preview, EM_CHARFROMPOS, 0, MAKELPARAM(cpt.x, cpt.y)));
                long ln = previewLineAt(app, static_cast<LONG>(LOWORD(got)));
                if (ln > 0) {
                    line = ln;
                    app.currentLine = ln;
                    selectHitRowByLine(app, ln);
                }
            }
            if (path.empty()) return 0;
            debugLog(std::string("WM_CONTEXTMENU lp=") + std::to_string(static_cast<long long>(lp)) +
                     " file=" + path + " line=" + std::to_string(line));
            menuShowContextMenu(app, target, sp, path, line);
            return 0;
        }
        case WM_APP_BATCH:
            drainPending(app);
            appUpdateStatus(app);
            return 0;
        case WM_APP_PROGRESS: {
            {
                std::lock_guard<std::mutex> g(app.mu);
                if (app.hasSnapshot) {
                    app.stats = app.snapshot;
                    app.hasStats = true;
                }
            }
            drainPending(app);
            appUpdateStatus(app);
            return 0;
        }
        case WM_APP_DONE:
            finishSearch(app);
            return 0;
        case WM_APP_APPS_READY: {
            {
                std::lock_guard<std::mutex> g(app.appsMu);
                app.apps.swap(app.pendingApps);
                app.pendingApps.clear();
                app.appsReady = true;
            }
            updateHint(app);
            return 0;
        }
        case WM_APP_SASH:
            applySash(app, static_cast<int>(wp), static_cast<int>(lp));
            return 0;
        case WM_APP_FOCUS_QUERY:
            ::SetFocus(app.editQuery);
            return 0;
        case WM_APP_START:
            appStartSearch(app);
            return 0;
        case WM_DESTROY: {
            if (app.aboutWin && ::IsWindow(app.aboutWin)) ::DestroyWindow(app.aboutWin);
            app.aboutWin = nullptr;
            if (!app.probe) saveGeometry(app, hwnd);
            app.closing = true;
            app.cancel = true;
            app.hwnd = nullptr;
            if (!app.probe) ::PostQuitMessage(0);
            app.release();  // 窗口这一份引用在这里交回（runGui 手里还有一份，不会当场析构）
            return 0;
        }
        default:
            break;
    }
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

}  // namespace gui
}  // namespace sf

// ------------------------------------------------------------------ GDI+（仅截图编码用）
// 关于页不再加载任何图片素材：没有收款码、没有打赏入口。
#include <cstdio>

#include <gdiplus.h>
#pragma comment(lib, "gdiplus.lib")

namespace sf {
namespace gui {
namespace {

const wchar_t kAboutClass[] = L"StrFindAboutWindow";

// ---------------------------------------------------------------- 关于窗口

struct AboutState {
    App* app = nullptr;
    HBRUSH bg = nullptr;
    HWND title = nullptr, intro = nullptr, note = nullptr;
    HWND btn = nullptr;
};

AboutState* aboutState(HWND h) {
    return reinterpret_cast<AboutState*>(::GetWindowLongPtrW(h, GWLP_USERDATA));
}

void aboutAddStatic(HWND win, const wchar_t* text, HFONT font, int x, int y, int cx, int cy,
                    HWND* store) {
    HWND st = ::CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_LEFT, x, y, cx, cy,
                                win, nullptr, g_instance, nullptr);
    ::SendMessageW(st, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    if (store) *store = st;
}

LRESULT CALLBACK aboutProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    AboutState* sp = aboutState(h);
    switch (msg) {
        case WM_NCCREATE: {
            CREATESTRUCTW* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            AboutState* s = new AboutState;
            s->app = reinterpret_cast<App*>(cs ? cs->lpCreateParams : nullptr);
            ::SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(s));
            break;
        }
        case WM_NCDESTROY: {
            if (sp) {
                if (sp->bg) ::DeleteObject(sp->bg);
                delete sp;
                ::SetWindowLongPtrW(h, GWLP_USERDATA, 0);
            }
            break;
        }
        case WM_ERASEBKGND: {
            RECT rc{};
            ::GetClientRect(h, &rc);
            if (sp && sp->bg) ::FillRect(reinterpret_cast<HDC>(wp), &rc, sp->bg);
            return 1;
        }
        case WM_CTLCOLORSTATIC: {
            if (!sp) break;
            HDC dc = reinterpret_cast<HDC>(wp);
            ::SetBkMode(dc, TRANSPARENT);
            HWND which = reinterpret_cast<HWND>(lp);
            COLORREF fg = color::kText;
            if (which == sp->note) fg = color::kMuted;
            ::SetTextColor(dc, fg);
            return reinterpret_cast<LRESULT>(sp->bg);
        }
        case WM_COMMAND:
            if (LOWORD(wp) == static_cast<UINT>(kIdAboutClose)) {
                ::DestroyWindow(h);
                return 0;
            }
            break;
        case WM_KEYDOWN:
            // Esc / Enter 关闭（对应 Tk 的 win.bind("<Escape>"/"<Return>")）
            if (wp == VK_ESCAPE || wp == VK_RETURN) {
                ::DestroyWindow(h);
                return 0;
            }
            break;
        case WM_CLOSE:
            ::DestroyWindow(h);
            return 0;
        case WM_DESTROY:
            if (sp && sp->app) sp->app->aboutWin = nullptr;
            break;
        default:
            break;
    }
    return ::DefWindowProcW(h, msg, wp, lp);
}

void registerAboutClass() {
    static bool done = false;
    if (done) return;
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = aboutProc;
    wc.hInstance = g_instance;
    wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;  // 自己在 WM_ERASEBKGND 里刷成面板色
    wc.lpszClassName = kAboutClass;
    if (::RegisterClassExW(&wc)) done = true;
}

}  // namespace

// ---------------------------------------------------------------- 使用说明

void appShowHelp(App& app) {
    std::wstring help = i18n::trw(
        "1) 选择目录 → 输入字符串 → 搜索（F5）\r\n"
        "2) 左表：每个文件的匹配数 / 命中行数（点表头排序）\r\n"
        "3) 左表选文件 → 右上匹配列表 → 右下显示该处上下 N 行\r\n"
        "4) 右键命中文件：打开方式 ▸ / 选择其他应用… / 复制路径 / 资源管理器中显示\r\n"
        "5) 双击条目：用上次使用的应用打开；Ctrl+Enter：打开并定位到行\r\n"
        "6) 命令行：StrFind --cli --root DIR --query STR --json");
    std::wstring title = i18n::trw("使用说明");
    ::MessageBoxW(app.hwnd ? app.hwnd : ::GetActiveWindow(), help.c_str(), title.c_str(),
                  MB_OK | MB_ICONINFORMATION);
}

// ---------------------------------------------------------------- 关于（纯文字，无打赏/收款码）

void appShowAbout(App& app) {
    if (app.aboutWin && ::IsWindow(app.aboutWin)) {
        ::BringWindowToTop(app.aboutWin);
        ::SetForegroundWindow(app.aboutWin);
        return;
    }
    registerAboutClass();

    const int pad = 18;
    const int textW = 336;
    const int clientW = textW + pad * 2;

    int y = pad;
    const int titleH = 22, introH = 104, noteH = 44, btnH = 26;
    y += titleH + 6;  // 标题
    y += introH;      // 简介
    const int noteY = y + 10;
    y = noteY + noteH;
    const int btnY = y + 14;
    const int clientH = btnY + btnH + pad;

    RECT wr = {0, 0, clientW, clientH};
    ::AdjustWindowRectEx(&wr, WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME, FALSE, 0);
    int winW = wr.right - wr.left, winH = wr.bottom - wr.top;

    // 相对主窗口水平居中、略高于主窗口顶端（与 Tk 版一致）
    int px = 0, py = 0, pw = clientW;
    if (app.hwnd) {
        RECT pr{};
        ::GetWindowRect(app.hwnd, &pr);
        px = pr.left;
        py = pr.top;
        pw = pr.right - pr.left;
    } else {
        RECT work{};
        if (::SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
            px = work.left + ((work.right - work.left) - clientW) / 2;
            py = work.top + 40;
            pw = clientW;
        }
    }
    int sx = px + (pw - winW) / 2;
    int sy = py - 20;
    if (sy < 0) sy = 0;

    HWND win = ::CreateWindowExW(0, kAboutClass, i18n::trw("关于 StrFind").c_str(),
                                 WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME, sx, sy, winW,
                                 winH, app.hwnd, nullptr, g_instance, &app);
    if (!win) return;
    app.aboutWin = win;
    AboutState* st = aboutState(win);
    if (!st) {
        ::DestroyWindow(win);
        return;
    }
    st->bg = ::CreateSolidBrush(color::kPanel);

    std::wstring aboutTitle = L"StrFind " SF_VERSION_STRINGW;
#if defined(SF_STORE_BUILD)
    aboutTitle += i18n::trw(" · Microsoft Store 版");
#endif
    aboutAddStatic(win, aboutTitle.c_str(), app.fontBold, pad, pad, clientW - pad * 2, titleH,
                   &st->title);
    std::wstring intro = i18n::trw(
        "指定目录搜索字符串，显示每个文件的匹配数量，\r\n"
        "预览匹配处上下 N 行，并可右键选择用哪个软件\r\n"
        "打开命中文件（支持定位到行）。\r\n"
        "\r\n"
        "纯原生 Win32 单文件，无运行时依赖。");
    aboutAddStatic(win, intro.c_str(), app.fontUI, pad, pad + titleH + 6, clientW - pad * 2,
                   introH, &st->intro);
#if defined(SF_STORE_BUILD)
    std::wstring note = i18n::trw(
        "本版本通过 Microsoft Store 免费提供。\r\n"
        "只在你选择的目录中读取文件，不联网、不上传任何内容。");
#else
    std::wstring note = i18n::trw("只在你选择的目录中读取文件，不联网、不上传任何内容。");
#endif
    aboutAddStatic(win, note.c_str(), app.fontSmall, pad, noteY, clientW - pad * 2, noteH,
                   &st->note);
    st->btn = ::CreateWindowExW(0, L"BUTTON", i18n::trw("关闭").c_str(),
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                clientW - pad - 88, btnY, 88, btnH, win,
                                reinterpret_cast<HMENU>(static_cast<intptr_t>(kIdAboutClose)),
                                g_instance, nullptr);
    ::SendMessageW(st->btn, WM_SETFONT, reinterpret_cast<WPARAM>(app.fontUI), TRUE);

    ::ShowWindow(win, SW_SHOW);
    ::UpdateWindow(win);
    ::SetForegroundWindow(win);
    ::SetFocus(win);
}

}  // namespace gui
}  // namespace sf

namespace sf {

using namespace gui;  // 本文件的界面实现都在 sf::gui 里

namespace {

// 注册主窗口类与分隔条类（进程内只成功注册一次）
ATOM registerGuiClasses() {
    if (g_classAtom) return g_classAtom;
    if (!g_instance) g_instance = ::GetModuleHandleW(nullptr);
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = wndProc;
    wc.hInstance = g_instance;
    wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = ::CreateSolidBrush(color::kBg);
    wc.lpszClassName = kClass;
    wc.hIcon = ::LoadIconW(g_instance, MAKEINTRESOURCEW(IDI_APPICON));
    if (!wc.hIcon) wc.hIcon = ::LoadIconW(nullptr, IDI_APPLICATION);
    ATOM atom = ::RegisterClassExW(&wc);
    if (!atom) return 0;

    WNDCLASSEXW sc = wc;
    sc.lpfnWndProc = splitWndProc;
    sc.lpszClassName = kSplitClass;
    sc.hbrBackground = nullptr;  // 背景自己在 WM_PAINT 里画，省掉一次擦除
    ATOM satom = ::RegisterClassExW(&sc);
    if (!satom) {
        ::UnregisterClassW(kClass, g_instance);
        return 0;
    }
    g_classAtom = atom;
    return atom;
}

HACCEL buildAccelTable() {
    static ACCEL accels[] = {
        {FVIRTKEY, VK_F5, static_cast<UINT>(kAccelSearch)},
        {FVIRTKEY | FCONTROL, 'O', static_cast<UINT>(kAccelBrowse)},
        {FVIRTKEY, VK_ESCAPE, static_cast<UINT>(kAccelStop)},
        {FVIRTKEY | FCONTROL | FSHIFT, 'C', static_cast<UINT>(kAccelCopyPath)},
        {FVIRTKEY | FCONTROL, VK_RETURN, static_cast<UINT>(kAccelLocate)},
        {FVIRTKEY | FCONTROL, 'F', static_cast<UINT>(kAccelFocusQuery)},
    };
    return ::CreateAcceleratorTableW(accels,
                                     static_cast<int>(sizeof(accels) / sizeof(accels[0])));
}

}  // namespace

namespace gui {

bool ensureComctl() {
    static bool ready = false;
    if (ready) return true;
    INITCOMMONCONTROLSEX icc;
    memset(&icc, 0, sizeof(icc));
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_UPDOWN_CLASS | ICC_STANDARD_CLASSES;
    if (!::InitCommonControlsEx(&icc)) return false;
    if (!g_richEditReady) {
        if (!::LoadLibraryW(L"Msftedit.dll")) return false;  // MSFTEDIT_CLASS 的来源
        g_richEditReady = true;
    }
    // IFileOpenDialog 需要 COM；STA 与进程同寿命，不配对 CoUninitialize
    ::CoInitialize(nullptr);
    if (!registerGuiClasses()) return false;
    ready = true;
    return true;
}

}  // namespace gui

bool guiAvailable() {
    if (!gui::ensureComctl()) return false;
    App* probe = new App;
    probe->probe = true;
    HWND hwnd = ::CreateWindowExW(0, kClass, L"StrFind 自检探针", WS_OVERLAPPEDWINDOW, 0, 0, 900,
                                  620, nullptr, nullptr, g_instance, probe);
    if (!hwnd) {
        probe->release();
        return false;
    }
    // 关键控件都建出来才算"界面可用"：少一个就是 MoveWindow 传 NULL 的隐患
    bool ok = probe->editRoot && probe->editQuery && probe->editInclude && probe->editExclude &&
              probe->listFiles && probe->listHits && probe->preview && probe->status &&
              probe->spinUpDown && probe->splitterV && probe->splitterH;
    ::DestroyWindow(hwnd);
    probe->release();
    return ok;
}

int runGui(const CliArgs& args) {
    // Per-monitor V2: WACK's DPI check looks for this API call (or a manifest entry).
    // Must run before the first window is created.
    ::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    // SF_DEBUG=1 才有输出：先写一行启动标记，便于确认跑的是哪个副本、日志是否可用。
    debugLog(std::string("gui start: build=") + SF_VERSION_FULL_STRING +
             " log=" + path::join(path::tempDir(), "strfind-native.log"));

    Config loaded;
    loaded.load();  // 默认位置（%APPDATA%\StrFind\config.json），不是显式路径
    if (!gui::ensureComctl()) {
        std::fputs("无法创建图形界面（通用控件 / RichEdit 初始化失败）。\n"
                   "可用命令行模式代替：StrFind --cli --root DIR --query STR\n",
                   stderr);
        return 3;
    }

    App* app = new App;
    app->config = loaded;
    i18n::setLanguage(i18n::fromCode(app->config.language()));
    int cw = 1280, ch = 800;
    LONG cx = CW_USEDEFAULT, cy = CW_USEDEFAULT;
    bool maximized = false;
    readWindowGeometry(app->config, cw, ch, cx, cy, maximized);

    HWND hwnd = ::CreateWindowExW(0, kClass, i18n::trw("StrFind 字符串查找").c_str(),
                                  WS_OVERLAPPEDWINDOW, cx, cy,
                                  cw, ch, nullptr, nullptr, g_instance, app);
    if (!hwnd) {
        app->release();
        std::fputs("无法创建图形界面（建窗失败，可能是没有可交互的桌面会话）。\n"
                   "可用命令行模式代替：StrFind --cli --root DIR --query STR\n",
                   stderr);
        return 3;
    }
    ::ShowWindow(hwnd, maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL);
    ::UpdateWindow(hwnd);
    // 激活之后再设焦点，查询框的光标才会立刻出现（见 WM_APP_FOCUS_QUERY 注释）。
    ::PostMessageW(hwnd, WM_APP_FOCUS_QUERY, 0, 0);

    if (!args.root.empty()) setWidgetText(app->editRoot, args.root);
    if (!args.query.empty()) {
        setWidgetText(app->editQuery, args.query);
        ::PostMessageW(hwnd, WM_APP_START, 0, 0);  // 建窗收尾后再搜，等价 Tk 的 after(80)
    }

    HACCEL accels = buildAccelTable();
    MSG msg;
    for (;;) {
        BOOL got = ::GetMessageW(&msg, nullptr, 0, 0);
        if (got <= 0) break;  // 0 = WM_QUIT，-1 = 出错
        HWND mh = msg.hwnd;
        bool mine = (mh != nullptr) && ((mh == hwnd) || (::GetAncestor(mh, GA_ROOT) == hwnd));
        if (mine && accels && ::TranslateAcceleratorW(hwnd, accels, &msg)) continue;
        if (mine && ::IsDialogMessageW(hwnd, &msg)) continue;
        ::TranslateMessage(&msg);
        ::DispatchMessageW(&msg);
    }
    if (accels) ::DestroyAcceleratorTable(accels);
    app->release();  // 窗口那一份在 WM_DESTROY 已交回，这里是 runGui 手里的一份
    return 0;
}

namespace {

bool pngEncoderClsid(CLSID* clsid) {
    UINT num = 0, size = 0;
    if (Gdiplus::GetImageEncodersSize(&num, &size) != Gdiplus::Ok || size == 0) return false;
    std::vector<unsigned char> buf(size);
    Gdiplus::ImageCodecInfo* info = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buf.data());
    if (Gdiplus::GetImageEncoders(num, size, info) != Gdiplus::Ok) return false;
    for (UINT i = 0; i < num; ++i) {
        if (::wcscmp(info[i].MimeType, L"image/png") == 0) {
            *clsid = info[i].Clsid;
            return true;
        }
    }
    return false;
}

void pumpMessages(HWND /*hwnd*/, int ms) {    ULONGLONG end = ::GetTickCount64() + static_cast<ULONGLONG>(ms);
    while (::GetTickCount64() < end) {
        MSG m{};
        while (::PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            if (m.message == WM_QUIT) return;
            ::TranslateMessage(&m);
            ::DispatchMessageW(&m);
        }
        ::Sleep(10);
    }
}

BOOL CALLBACK countChildrenProc(HWND h, LPARAM lParam) {
    (void)h;
    (*reinterpret_cast<LONG*>(lParam))++;
    return TRUE;
}

}  // namespace

int runGuiSnapshot(const std::string& outPath, const CliArgs& args) {
    Config loaded;
    loaded.load();
    i18n::setLanguage(i18n::fromCode(loaded.language()));
    if (!gui::ensureComctl()) {
        std::fputs("通用控件 / RichEdit 初始化失败\n", stderr);
        return 3;
    }
    App* app = new App;
    app->config = loaded;
    int cw = 1280, ch = 800;
    LONG cx = CW_USEDEFAULT, cy = CW_USEDEFAULT;
    bool maximized = false;
    readWindowGeometry(app->config, cw, ch, cx, cy, maximized);

    std::wstring snapshotTitle = i18n::trw("StrFind 字符串查找") + L" (snapshot)";
    HWND hwnd = ::CreateWindowExW(0, kClass, snapshotTitle.c_str(), WS_OVERLAPPEDWINDOW,
                                  cx, cy, cw, ch, nullptr, nullptr, g_instance, app);
    if (!hwnd) {
        app->release();
        std::fputs("无法创建主窗口（可能没有可交互的桌面会话）\n", stderr);
        return 3;
    }
    ::ShowWindow(hwnd, SW_SHOWNORMAL);
    ::UpdateWindow(hwnd);
    pumpMessages(hwnd, 700);
    ::PostMessageW(hwnd, WM_APP_FOCUS_QUERY, 0, 0);  // 与 runGui 一致：激活后再设焦点
    pumpMessages(hwnd, 200);

    std::string root = args.root.empty() ? path::currentDir() : args.root;
    std::string query = args.query.empty() ? std::string("TODO") : args.query;
    setWidgetText(app->editRoot, root);
    setWidgetText(app->editQuery, query);
    // Mirror a few CLI options into the real widgets so Store screenshots can
    // show filters / regex / whole-word without a separate test-only UI path.
    if (!args.include.empty()) setWidgetText(app->editInclude, args.include);
    if (!args.exclude.empty()) setWidgetText(app->editExclude, args.exclude);
    if (args.caseSensitive) ::SendMessageW(app->chkCase, BM_SETCHECK, BST_CHECKED, 0);
    if (args.wholeWord) ::SendMessageW(app->chkWord, BM_SETCHECK, BST_CHECKED, 0);
    if (args.useRegex) ::SendMessageW(app->chkRegex, BM_SETCHECK, BST_CHECKED, 0);
    if (args.context != 10) setWidgetText(app->spinCtx, fmtInt(args.context));
    pumpMessages(hwnd, 200);
    ::PostMessageW(hwnd, WM_APP_START, 0, 0);

    // 等搜索真正结束（结果是后台线程 PostMessage 回来的，所以必须持续泵消息）
    ULONGLONG deadline = ::GetTickCount64() + 15000;
    while (app->running.load() && ::GetTickCount64() < deadline) pumpMessages(hwnd, 60);
    pumpMessages(hwnd, 400);

    LONG rows = static_cast<LONG>(::SendMessageW(app->listFiles, LVM_GETITEMCOUNT, 0, 0));
    // 选中一行：走的是真实的通知链（NM 选中 → showFile → 填匹配列表 → 渲染 ±N 行预览）。
    // --shot-file 可以挑第 N 个文件，让 Store 截图能展示不同的文件/上下文。
    int fileIdx = args.shotFile >= 0 ? args.shotFile : 0;
    if (rows > 0 && fileIdx < rows) {
        LVITEMW it{};
        it.mask = LVIF_STATE;
        it.state = LVIS_SELECTED | LVIS_FOCUSED;
        it.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
        ::SendMessageW(app->listFiles, LVM_SETITEMSTATE, static_cast<WPARAM>(fileIdx),
                       reinterpret_cast<LPARAM>(&it));
        pumpMessages(hwnd, 600);
    }
    LONG hitRows = static_cast<LONG>(::SendMessageW(app->listHits, LVM_GETITEMCOUNT, 0, 0));
    // --shot-hit 再挑第 N 个匹配点，预览区会随之滚动/高亮。
    if (args.shotHit >= 0 && hitRows > 0 && args.shotHit < hitRows) {
        LVITEMW hit{};
        hit.mask = LVIF_STATE;
        hit.state = LVIS_SELECTED | LVIS_FOCUSED;
        hit.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
        ::SendMessageW(app->listHits, LVM_SETITEMSTATE, static_cast<WPARAM>(args.shotHit),
                       reinterpret_cast<LPARAM>(&hit));
        pumpMessages(hwnd, 600);
    }
    // 取证：把命中列表里"真正被选中"的那一行的三列文本读出来，
    // 用来核对"选中的匹配行 ↔ 预览窗口区间"是否一致（R3 的接线是否正确）
    LONG selHit = static_cast<LONG>(::SendMessageW(app->listHits, LVM_GETNEXTITEM, (WPARAM)-1,
                                                   LVNI_SELECTED));
    std::string selText;
    if (selHit >= 0) {
        for (int col = 0; col < 3; ++col) {
            wchar_t buf[512] = {0};
            LVITEMW txt;
            memset(&txt, 0, sizeof(txt));
            txt.mask = LVIF_TEXT;
            txt.iItem = selHit;
            txt.iSubItem = col;
            txt.pszText = buf;
            txt.cchTextMax = 511;
            ::SendMessageW(app->listHits, LVM_GETITEMTEXTW, static_cast<WPARAM>(selHit),
                           reinterpret_cast<LPARAM>(&txt));
            selText += (col ? " | " : "") + utf16ToUtf8(buf);
        }
        if (selText.size() > 70) selText = selText.substr(0, 70) + "...";
    }
    LONG kids = 0;
    ::EnumChildWindows(hwnd, countChildrenProc, reinterpret_cast<LPARAM>(&kids));

    // 截图：先同步刷一遍待重绘区域，再走 WM_PRINT 渲染（见下面的说明）。
    ::SetForegroundWindow(hwnd);
    ::BringWindowToTop(hwnd);
    ::RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
    ::UpdateWindow(hwnd);
    pumpMessages(hwnd, 300);
    bool saved = false;
    RECT rc{};
    ::GetWindowRect(hwnd, &rc);
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    // GDI+ 必须先 GdiplusStartup：没有它直接调 Bitmap/GetImageEncodersSize 就是 0xC0000005。
    // 关于对话框那边也各自 start 一次，GDI+ 内部是引用计数的，成对调用安全。
    ULONG_PTR gpToken = 0;
    Gdiplus::GdiplusStartupInput gpInput;
    bool gpOk = (Gdiplus::GdiplusStartup(&gpToken, &gpInput, nullptr) == Gdiplus::Ok);
    if (w > 8 && h > 8 && gpOk) {
        HDC screen = ::GetDC(hwnd);
        HDC mem = ::CreateCompatibleDC(screen);
        HBITMAP bmp = ::CreateCompatibleBitmap(screen, w, h);
        HGDIOBJ old = ::SelectObject(mem, bmp);
        // WM_PRINT：窗口树同步画进内存 DC（纯 GDI，不经 DWM 合成层，不会截到上一帧）。
        // PrintWindow(PW_RENDERFULLCONTENT) 依赖 DWM 合成，界面刚更新时偶尔还是旧内容
        // （历史故障：截图里列表/预览是空的）。代价是标题栏按经典样式绘制，
        // 对商店截图来说可以接受，换来的可复现性更重要。
        ::SendMessageW(hwnd, WM_PRINT, reinterpret_cast<WPARAM>(mem),
                       PRF_CLIENT | PRF_CHILDREN | PRF_ERASEBKGND | PRF_NONCLIENT);
        ::SelectObject(mem, old);
        ::DeleteDC(mem);
        ::ReleaseDC(hwnd, screen);
        CLSID clsid;
        if (bmp && pngEncoderClsid(&clsid)) {
            Gdiplus::Bitmap src(bmp, nullptr);  // Bitmap 接管 bmp 的生命周期
            if (src.GetLastStatus() == Gdiplus::Ok) {
                std::wstring dst = utf8ToUtf16(path::abspath(outPath));
                saved = (src.Save(dst.c_str(), &clsid) == Gdiplus::Ok);
            } else {
                ::DeleteObject(bmp);
            }
        } else if (bmp) {
            ::DeleteObject(bmp);
        }
    }
    if (gpOk) Gdiplus::GdiplusShutdown(gpToken);

    std::wstring hintText;
    bool hintVisible = false;
    RECT hintRect{};
    if (app->lblHint) {
        hintVisible = ::IsWindowVisible(app->lblHint) != FALSE;
        ::GetWindowRect(app->lblHint, &hintRect);
        wchar_t buf[512] = {0};
        ::GetWindowTextW(app->lblHint, buf, 511);
        hintText = buf;
    }
    POINT hintPt{hintRect.left, hintRect.top};
    ::ScreenToClient(hwnd, &hintPt);
    RECT wr{};
    ::GetWindowRect(hwnd, &wr);
    RECT fr{};
    if (app->grpFiles) ::GetWindowRect(app->grpFiles, &fr);
    // 光标探测（回归用）：启动后查询框应当既有焦点又有可见光标。
    HWND focusWnd = ::GetFocus();
    GUITHREADINFO gti;
    memset(&gti, 0, sizeof(gti));
    gti.cbSize = sizeof(gti);
    bool caretUp = ::GetGUIThreadInfo(::GetCurrentThreadId(), &gti) && gti.hwndCaret != nullptr;
    std::string focusTag = (focusWnd == app->editQuery) ? "query" : "other";
    std::string summary = "界面自检：文件列表 " + fmtInt(rows) + " 行，匹配列表 " + fmtInt(hitRows) +
                          " 行，子控件 " + fmtInt(kids) + " 个，截图 " +
                          std::string(saved ? "已保存" : "失败") + " → " + path::abspath(outPath) +
                          "\n  窗口 " + fmtInt(w) + "x" + fmtInt(h) + "，提示条 " +
                          (hintVisible ? "可见" : "隐藏") + " 客户区(" + fmtInt(hintPt.x) + "," +
                          fmtInt(hintPt.y) + ")，文件组客户区top=" +
                          fmtInt(fr.top - wr.top) + "，文本=" + utf16ToUtf8(hintText) +
                          "\n  选中的匹配行 #" + fmtInt(selHit) + "：" + selText +
                          "\n  焦点=" + focusTag + " 光标=" + (caretUp ? "有" : "无") + "\n";
    std::fputs(summary.c_str(), stdout);
    // ASCII-only marker line for scripts/tests (the readable summary above is localized).
    std::fputs(("shot-summary: file-rows=" + fmtInt(rows) + " hit-rows=" + fmtInt(hitRows) +
                " children=" + fmtInt(kids) + " saved=" + (saved ? "1" : "0") + "\n")
                   .c_str(),
               stdout);
    std::fflush(stdout);

    ::PostMessageW(hwnd, WM_CLOSE, 0, 0);
    pumpMessages(hwnd, 500);
    app->release();
    if (!saved) return 1;
    return rows > 0 ? 0 : 1;
}

// 语言冒烟：真窗口 + 真 WM_COMMAND，一次跑完 5 种语言的切换与回写。
// 用临时配置文件，不碰用户自己的配置；退出码 = 失败的断言数。
int runLangSmoke(const CliArgs& args) {
    (void)args;
    if (!gui::ensureComctl()) {
        std::fputs("common controls / RichEdit init failed\n", stderr);
        return 3;
    }
    std::string cfgPath = path::join(path::tempDir(), "strfind-lang-smoke.json");
    Config cfg(cfgPath);
    cfg.setLanguage("zh-CN");
    cfg.save();
    i18n::setLanguage(i18n::Language::ZhCN);

    App* app = new App;
    app->config = cfg;
    HWND hwnd = ::CreateWindowExW(0, kClass, i18n::trw("StrFind 字符串查找").c_str(),
                                  WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 1100, 820,
                                  nullptr, nullptr, g_instance, app);
    if (!hwnd) {
        app->release();
        std::fputs("cannot create main window (no interactive desktop?)\n", stderr);
        return 3;
    }
    ::ShowWindow(hwnd, SW_SHOWNORMAL);
    ::UpdateWindow(hwnd);
    pumpMessages(hwnd, 500);

    int fails = 0;
    auto report = [&](const char* name, bool ok, const std::string& got) {
        std::string line = std::string(ok ? "PASS  " : "FAIL  ") + name;
        if (!ok) {
            ++fails;
            line += "   [got=" + got + "]";
        }
        std::fputs((line + "\n").c_str(), stdout);
    };
    auto wtext = [](HWND h) -> std::string {
        wchar_t buf[1024] = {0};
        if (h) ::GetWindowTextW(h, buf, 1023);
        return utf16ToUtf8(buf);
    };
    auto mtext = [](HMENU m, int pos) -> std::string {
        wchar_t buf[256] = {0};
        if (m) ::GetMenuStringW(m, static_cast<UINT>(pos), buf, 255, MF_BYPOSITION);
        return utf16ToUtf8(buf);
    };

    const i18n::Language kLangs[] = {i18n::Language::ZhCN, i18n::Language::En, i18n::Language::Ja,
                                     i18n::Language::Ko, i18n::Language::ZhTW};

    HMENU bar = ::GetMenu(hwnd);
    report("initial title", wtext(hwnd) == i18n::tr("StrFind 字符串查找"), wtext(hwnd));
    report("two top-level menus", bar && ::GetMenuItemCount(bar) == 2,
           bar ? fmtInt(::GetMenuItemCount(bar)) : "no menu");

    for (int i = 0; i < 5; ++i) {
        ::SendMessageW(hwnd, WM_COMMAND, static_cast<WPARAM>(IDM_HELP_LANG_BASE + i), 0);
        pumpMessages(hwnd, 250);
        const std::string lang = i18n::code(kLangs[i]);
        bar = ::GetMenu(hwnd);
        HMENU help = bar ? ::GetSubMenu(bar, 1) : nullptr;
        HMENU langMenu = help ? ::GetSubMenu(help, 3) : nullptr;
        report((lang + " selected").c_str(), i18n::current() == kLangs[i],
               i18n::code(i18n::current()));
        report((lang + " window title").c_str(), wtext(hwnd) == i18n::tr("StrFind 字符串查找"),
               wtext(hwnd));
        report((lang + " help menu").c_str(), mtext(bar, 1) == i18n::tr("帮助"), mtext(bar, 1));
        report((lang + " language menu").c_str(), mtext(help, 3) == i18n::tr("语言"),
               mtext(help, 3));
        report((lang + " query label").c_str(), wtext(app->lblQuery) == i18n::tr("字符串:"),
               wtext(app->lblQuery));
        report((lang + " search button").c_str(), wtext(app->btnSearch) == i18n::tr("搜索 (F5)"),
               wtext(app->btnSearch));
        report((lang + " files group").c_str(), wtext(app->grpFiles) == i18n::tr("匹配的文件"),
               wtext(app->grpFiles));
        report((lang + " preview hint").c_str(),
               wtext(app->lblPreviewHead) == i18n::tr("选择一个匹配以查看上下文"),
               wtext(app->lblPreviewHead));
        wchar_t col[256] = {0};
        LVCOLUMNW lc{};
        lc.mask = LVCF_TEXT;
        lc.pszText = col;
        lc.cchTextMax = 255;
        ::SendMessageW(app->listFiles, LVM_GETCOLUMNW, 0, reinterpret_cast<LPARAM>(&lc));
        const std::string col0 = utf16ToUtf8(col);
        report((lang + " first column").c_str(), col0 == i18n::tr("文件"), col0);
        int checked = 0, checkedAt = -1;
        for (int k = 0; k < 5; ++k) {
            if (::GetMenuState(langMenu, static_cast<UINT>(k), MF_BYPOSITION) & MF_CHECKED) {
                ++checked;
                checkedAt = k;
            }
        }
        report((lang + " radio check").c_str(), checked == 1 && checkedAt == i,
               fmtInt(checkedAt) + " of " + fmtInt(checked));
        Config saved(cfgPath);
        saved.load();
        report((lang + " saved to config").c_str(), saved.language() == lang, saved.language());
    }

    // 关于页：回到简体中文再打开，确认是纯文字说明（无收款码 / 无打赏）
    ::SendMessageW(hwnd, WM_COMMAND, static_cast<WPARAM>(IDM_HELP_LANG_BASE + 0), 0);
    pumpMessages(hwnd, 300);
    ::SendMessageW(hwnd, WM_COMMAND, static_cast<WPARAM>(IDM_HELP_ABOUT), 0);
    pumpMessages(hwnd, 400);
    HWND about = app->aboutWin;
    report("about window opened", about && ::IsWindow(about), about ? "yes" : "missing");
    if (about) {
        report("about window title", wtext(about) == i18n::tr("关于 StrFind"), wtext(about));
        struct ChildTexts {
            std::vector<std::wstring> texts;
        } texts;
        ::EnumChildWindows(
            about,
            [](HWND child, LPARAM lp) -> BOOL {
                auto* t = reinterpret_cast<ChildTexts*>(lp);
                wchar_t buf[1024] = {0};
                ::GetWindowTextW(child, buf, 1023);
                if (buf[0]) t->texts.push_back(buf);
                return TRUE;
            },
            reinterpret_cast<LPARAM>(&texts));
        std::wstring joined;
        for (size_t i = 0; i < texts.texts.size(); ++i) joined += texts.texts[i] + L"\n";
        report("about has intro/note/close", texts.texts.size() >= 4, fmtInt(texts.texts.size()));
        report("about intro text",
               joined.find(utf8ToUtf16("纯原生 Win32 单文件，无运行时依赖。")) !=
                   std::wstring::npos,
               utf16ToUtf8(joined.substr(0, 160)));
        report("about privacy note",
               joined.find(i18n::trw("只在你选择的目录中读取文件，不联网、不上传任何内容。")) !=
                   std::wstring::npos,
               "");
        report("about has no donation remnants",
               joined.find(L"打赏") == std::wstring::npos && joined.find(L"扫码") == std::wstring::npos &&
                   joined.find(L"咖啡") == std::wstring::npos,
               "");
        report("about close button", joined.find(i18n::trw("关闭")) != std::wstring::npos, "");
        ::PostMessageW(about, WM_CLOSE, 0, 0);
        pumpMessages(hwnd, 300);
    }

    ::PostMessageW(hwnd, WM_CLOSE, 0, 0);
    pumpMessages(hwnd, 500);
    app->release();
    std::fputs(("lang-smoke: " + fmtInt(fails) + " failed\n").c_str(), stdout);
    std::fflush(stdout);
    return fails;
}

}  // namespace sf

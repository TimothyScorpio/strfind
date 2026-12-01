// sf_gui_internal.h —— GUI 内部共享定义（主窗口 / 预览 / 右键菜单三个 .cpp 共用）。
#pragma once

#include <windows.h>

#include <atomic>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "sf_config.h"
#include "sf_engine.h"
#include "sf_opener.h"
#include "sf_text.h"

namespace sf {
namespace gui {

// 配色与 strfind/ui/theme.py 的 COLORS 一致（COLORREF 是 0x00BBGGRR）
namespace color {
constexpr COLORREF kBg = RGB(0xF4, 0xF5, 0xF7);
constexpr COLORREF kPanel = RGB(0xFF, 0xFF, 0xFF);
constexpr COLORREF kBorder = RGB(0xD6, 0xD9, 0xDE);
constexpr COLORREF kText = RGB(0x1F, 0x23, 0x28);
constexpr COLORREF kMuted = RGB(0x6B, 0x72, 0x80);
constexpr COLORREF kAccent = RGB(0x1A, 0x7F, 0x37);
constexpr COLORREF kDanger = RGB(0xB4, 0x23, 0x18);
constexpr COLORREF kWarn = RGB(0x8A, 0x5A, 0x00);
constexpr COLORREF kCodeBg = RGB(0xFB, 0xFB, 0xFD);
constexpr COLORREF kCodeLineNo = RGB(0x9A, 0xA0, 0xA6);
constexpr COLORREF kCodeCtx = RGB(0x24, 0x29, 0x2F);
constexpr COLORREF kCodeHit = RGB(0xF3, 0xF7, 0xED);
constexpr COLORREF kCodeMatch = RGB(0xFF, 0xE0, 0x8A);
constexpr COLORREF kCodeSep = RGB(0xC3, 0xC8, 0xCF);
constexpr COLORREF kCodeHeadBg = RGB(0xEC, 0xEF, 0xF3);
constexpr COLORREF kTreeSel = RGB(0xCF, 0xE3, 0xF7);
}  // namespace color

// 控件 id
enum CtrlId {
    IDC_ROOT = 1001,
    IDC_BROWSE,
    IDC_HISTORY,
    IDC_QUERY,
    IDC_CASE,
    IDC_WORD,
    IDC_REGEX,
    IDC_CTXSPIN,
    IDC_SEARCH,
    IDC_STOP,
    IDC_INCLUDE,
    IDC_EXCLUDE,
    IDC_RECURSIVE,
    IDC_SKIPBIN,
    IDC_LIST_FILES,
    IDC_LIST_HITS,
    IDC_PREVIEW,
    IDC_STATUS,
    IDC_MENUBAR = 2001,
    IDM_FILE_BROWSE = 3001,
    IDM_FILE_RECENT,  // 之后连续 N 个是最近目录
    IDM_FILE_RECENT_CLEAR = 3100,
    IDM_FILE_COPY_PATH = 3201,
    IDM_FILE_EXIT = 3202,
    IDM_HELP_USING = 3301,
    IDM_HELP_ABOUT = 3302,
    IDM_HELP_LANG_BASE = 3310,   // + 0..4 = 简体中文 / English / 日本語 / 한국어 / 繁體中文
    IDM_CTX_BASE = 4000,
};

// 后台线程 → UI 线程的消息
#define WM_APP_BATCH (WM_APP + 1)       // 有一批 FileHit 落地
#define WM_APP_PROGRESS (WM_APP + 2)    // 进度快照
#define WM_APP_DONE (WM_APP + 3)        // 搜索结束
#define WM_APP_APPS_READY (WM_APP + 4)  // 应用发现完成

struct MenuAction {
    std::string action;   // 与 menu.py 的 ACTION_* 同名
    std::string label;
    std::string accel;
    bool enabled = true;
    int appIndex = -1;      // 指向 App::apps
    int payloadInt = 0;
    std::string payloadStr;
};

struct App;

// sf_gui_preview.cpp
void previewRender(App& app, const text::Window& win, const FileHit* hit, const Matcher& matcher,
                   int centerLine);
void previewClear(App& app, const std::wstring& tip);
void previewCopySelection(App& app);

// sf_gui_menu.cpp
void menuShowContextMenu(App& app, HWND list, POINT screenPt, const std::string& path, long line);
void menuRunAction(App& app, const MenuAction& act);
void menuMeasureItem(MEASUREITEMSTRUCT* mis);
void menuDrawItem(const DRAWITEMSTRUCT* dis);
// 双击/Enter：用上次使用的应用打开当前文件
void menuOpenWithLastApp(App& app);

// 通用工具（sf_gui.cpp 提供）
std::string widgetText(HWND h);
void setWidgetText(HWND h, const std::string& utf8);
void appStatus(App& app, const std::string& text, bool error = false, bool warn = false);
void appUpdateStatus(App& app);
void appCopyClipboard(HWND owner, const std::string& utf8);
bool appCollectOptions(App& app, SearchOptions& out, std::wstring& errorTip);
void appStartSearch(App& app);
void appStopSearch(App& app);
void appLoadAppsAsync(App& app);
void appShowHelp(App& app);
void appShowAbout(App& app);

struct App {
    HWND hwnd = nullptr;
    HWND editRoot = nullptr, editQuery = nullptr, editInclude = nullptr, editExclude = nullptr;
    HWND btnBrowse = nullptr, btnHistory = nullptr, btnSearch = nullptr, btnStop = nullptr;
    HWND chkCase = nullptr, chkWord = nullptr, chkRegex = nullptr, chkRec = nullptr, chkBin = nullptr;
    HWND spinCtx = nullptr, listFiles = nullptr, listHits = nullptr, preview = nullptr;
    HWND status = nullptr, lblRoot = nullptr, lblQuery = nullptr, lblInc = nullptr, lblExc = nullptr;
    HWND lblCtxPre = nullptr, lblCtxPost = nullptr, lblPreviewHead = nullptr, lblHint = nullptr;
    HWND grpFiles = nullptr, grpHits = nullptr, grpPreview = nullptr;
    HWND splitterV = nullptr, splitterH = nullptr;
    // 追加成员（其余 .cpp 不依赖这些名字）
    HWND spinUpDown = nullptr;    // IDC_CTXSPIN 文本框（spinCtx）的 up-down 伙伴
    HMENU menuBar = nullptr;      // 整条菜单栏（切换语言时重建）
    HMENU menuRecent = nullptr;   // "最近目录"子菜单，WM_INITMENUPOPUP 时重建
    HMENU menuLang = nullptr;     // 语言子菜单，切换后勾选当前项
    HWND aboutWin = nullptr;      // 关于窗口（重复调用只置顶，对应 Python 的 _about_win）
    bool appsReady = false;       // 应用发现线程已回传（提示区要写"已发现 N 个可用打开方式"）
    bool probe = false;           // 自检探针窗口：不起线程、不写配置、不 PostQuitMessage
    Matcher lastMatcher;          // 上次搜索的模式（预览高亮用，对应 Python 的 self._pattern）
    float fracV = 0.42f;   // 左右分栏比例
    float fracH = 0.32f;   // 右侧上下分栏比例

    HFONT fontUI = nullptr, fontSmall = nullptr, fontBold = nullptr, fontMono = nullptr;

    Config config;
    text::TextCache cache{8};

    std::vector<FileHit> hits;
    std::vector<std::string> rowPaths;       // 文件列表行序 → 路径
    std::vector<std::pair<std::string, size_t>> pathIndex;
    std::string currentFile;
    long currentLine = 0;
    bool sortReverse = true;
    int sortColumn = 1;                       // 默认按"匹配数"
    bool sortPending = false;

    SearchStats stats;
    bool hasStats = false;
    std::atomic<bool> running{false};
    std::atomic<bool> cancel{false};
    std::atomic<bool> closing{false};

    std::mutex mu;                            // 保护 pending / snapshot
    std::vector<FileHit> pending;
    SearchStats snapshot;
    bool hasSnapshot = false;
    bool finished = false;

    std::vector<AppSpec> apps;
    std::mutex appsMu;
    std::vector<AppSpec> pendingApps;
    std::string statusText = "就绪";
    bool statusIsError = false;
    std::string hintBase =
        "右键命中文件 → 打开方式 | Enter 预览 | Ctrl+Enter 定位到行 | Ctrl+Shift+C 复制路径";
    std::string configNote;

    // 预览区字符位置 → 文件行号
    std::vector<std::pair<LONG, long>> previewMap;
    LONG hitListTop = 0;

    std::atomic<int> refs{1};
    void addRef() { refs.fetch_add(1); }
    void release() {
        if (refs.fetch_sub(1) == 1) {
            if (fontUI) ::DeleteObject(fontUI);
            if (fontSmall) ::DeleteObject(fontSmall);
            if (fontBold) ::DeleteObject(fontBold);
            if (fontMono) ::DeleteObject(fontMono);
            delete this;
        }
    }

    size_t indexOf(const std::string& path) const {
        for (size_t i = 0; i < pathIndex.size(); ++i)
            if (pathIndex[i].first == path) return pathIndex[i].second;
        return static_cast<size_t>(-1);
    }
};

}  // namespace gui
}  // namespace sf

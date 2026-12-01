// sf_gui_menu.cpp —— 右键菜单 (R5)：复刻 strfind/ui/menu.py 的 build_menu_plan 与动作分发。
//
// 菜单项用 MFT_OWNERDRAW 自绘，为的是把"定位到行""Ctrl+Enter"这类提示**右对齐**显示，
// 与 Tk 的 accelerator 观感一致（原生 MF_STRING 做不到）。
#include "sf_gui_internal.h"
#include "sf_i18n.h"

#include <commctrl.h>
#include <commdlg.h>

#include <algorithm>
#include <string>
#include <vector>

#include "sf_util.h"

namespace sf {
namespace gui {
namespace {

// 与 menu.py 的 ACTION_* 逐字同名
const char kActOpenSpec[] = "open_spec";
const char kActOpenDefault[] = "open_default";
const char kActOpenAs[] = "open_as";
const char kActLocate[] = "locate";
const char kActReveal[] = "reveal";
const char kActCopyPath[] = "copy_path";
const char kActCopyName[] = "copy_name";
const char kActCopyLine[] = "copy_line";
const char kActCopyAll[] = "copy_all";
const char kActTerminal[] = "terminal";
const char kActAddApp[] = "add_app";
const char kActRemoveApp[] = "remove_app";

// TrackPopupMenu 是模态的，弹出期间用一份静态表即可；id 在整棵菜单里唯一。
std::vector<MenuAction>& currentMenu() {
    static std::vector<MenuAction> s;
    return s;
}

HFONT& menuFont() {
    static HFONT f = nullptr;
    return f;
}

struct MenuBuilder {
    HMENU menu;
    int& nextId;

    int item(const MenuAction& a) {
        MENUITEMINFOW mi{};
        mi.cbSize = sizeof(mi);
        mi.fMask = MIIM_ID | MIIM_STATE | MIIM_FTYPE;
        mi.fType = MFT_OWNERDRAW;
        mi.fState = a.enabled ? MFS_ENABLED : MFS_DISABLED;
        mi.wID = static_cast<UINT>(nextId);
        ::InsertMenuItemW(menu, static_cast<UINT>(-1), TRUE, &mi);
        currentMenu().push_back(a);
        return nextId++;
    }
    void sep() {
        MENUITEMINFOW mi{};
        mi.cbSize = sizeof(mi);
        mi.fMask = MIIM_FTYPE | MIIM_ID;
        mi.fType = MFT_SEPARATOR;
        mi.wID = static_cast<UINT>(nextId);
        ::InsertMenuItemW(menu, static_cast<UINT>(-1), TRUE, &mi);
        // 分隔符也要占一个槽位：菜单 id 与 currentMenu() 下标必须严格一一对应
        MenuAction a;
        a.action = "sep";
        a.enabled = false;
        currentMenu().push_back(a);
        ++nextId;
    }
    HMENU submenu(const std::string& label, bool enabled = true) {
        HMENU sub = ::CreatePopupMenu();
        MENUITEMINFOW mi{};
        mi.cbSize = sizeof(mi);
        mi.fMask = MIIM_ID | MIIM_SUBMENU | MIIM_STRING | MIIM_STATE;
        mi.wID = static_cast<UINT>(nextId);
        mi.hSubMenu = sub;
        std::wstring w = utf8ToUtf16(label);
        mi.dwTypeData = const_cast<LPWSTR>(w.c_str());
        mi.cch = static_cast<UINT>(w.size());
        mi.fState = enabled ? MFS_ENABLED : MFS_DISABLED;
        ::InsertMenuItemW(menu, static_cast<UINT>(-1), TRUE, &mi);
        MenuAction head;
        head.label = label;
        head.enabled = enabled;
        currentMenu().push_back(head);
        ++nextId;
        return sub;
    }
};

MenuAction act(const char* action, const std::string& label, const std::string& accel = "",
               bool enabled = true) {
    MenuAction a;
    a.action = action;
    a.label = label;
    a.accel = accel;
    a.enabled = enabled;
    return a;
}

// ---- 动作实现（对应 MainWindow._act）----

void copyLineText(App& app, const std::string& path, long line) {
    if (line <= 0) {
        appStatus(app, i18n::tr("没有可复制的行"), false, true);
        return;
    }
    text::ReadResult rr = app.cache.lines(path);
    if (!rr.ok) {
        appStatus(app, i18n::trf("读取失败：{0}", {rr.osError}), true);
        return;
    }
    if (line <= static_cast<long>(rr.lines.size())) {
        appCopyClipboard(app.hwnd, rr.lines[static_cast<size_t>(line - 1)]);
        appStatus(app,
                  i18n::trf("已复制第 {0} 行（{1} 字符）",
                            {fmtInt(line),
                             fmtInt(static_cast<int64_t>(
                                 utf8Length(rr.lines[static_cast<size_t>(line - 1)])))}));
    } else {
        appStatus(app, i18n::tr("行号超出范围"), false, true);
    }
}

void copyAllMatches(App& app, const std::string& path) {
    size_t idx = app.indexOf(path);
    if (idx == static_cast<size_t>(-1)) return;
    const FileHit& hit = app.hits[idx];
    std::string text = "# " + path + "  " +
                       i18n::trf("匹配 {0} 处 / {1} 行",
                                 {fmtInt(hit.occurrences), fmtInt(hit.hitLines())}) +
                       "  [" + hit.encoding + "]";
    for (size_t i = 0; i < hit.hits.size(); ++i) {
        const LineHit& h = hit.hits[i];
        text += "\n" + fmtInt(h.lineNo) + ": (×" + fmtInt(h.count) + ") " + h.excerpt;
    }
    appCopyClipboard(app.hwnd, text);
    appStatus(app, "已复制该文件全部匹配结果");
}

void openWithApp(App& app, const AppSpec& spec, long line) {
    long target = spec.supportsLine() ? line : 0;
    debugLog("openWith: app=" + spec.name + " exe=" + spec.exe + " path=" + spec.path +
             " file=" + app.currentFile + " target=" + std::to_string(target));
    LaunchResult res = launch(spec, app.currentFile, target);
    {
        std::string tail;
        for (size_t i = 0; i < res.command.size(); ++i) {
            if (i) tail.push_back(' ');
            tail += res.command[i];
        }
        debugLog("openWith result: ok=" + std::to_string(static_cast<int>(res.ok())) +
                 " fallback=" + std::to_string(static_cast<int>(res.fallback)) +
                 " error=" + res.error + " cmd=" + tail);
    }
    if (res.ok()) {
        app.config.setLastApp(spec.name);
        app.config.save();
        if (!app.config.fallbackNote().empty()) app.configNote = app.config.fallbackNote();
    }
    if (res.ok() && !res.fallback)
        appStatus(app, i18n::trf("已用 {0} 打开 {1}",
                                 {i18n::tr(spec.name.c_str()),
                                  path::basename(app.currentFile)}));
    else if (res.fallback)
        appStatus(app, i18n::trf("{0} 启动失败（{1}），已改用默认程序",
                                 {i18n::tr(spec.name.c_str()), res.error}), false, true);
    else
        appStatus(app, res.error.empty() ? i18n::tr("打开失败") : res.error, true);
}

void locateLine(App& app, long line) {
    if (line <= 0) {
        appStatus(app, i18n::tr("无法确定行号"), false, true);
        return;
    }
    const std::string last = app.config.lastApp();
    int pick = -1;
    for (size_t i = 0; i < app.apps.size(); ++i) {
        if (app.apps[i].supportsLine() && app.apps[i].name == last) {
            pick = static_cast<int>(i);
            break;
        }
    }
    if (pick < 0) {
        for (size_t i = 0; i < app.apps.size(); ++i) {
            if (app.apps[i].supportsLine()) {
                pick = static_cast<int>(i);
                break;
            }
        }
    }
    if (pick < 0) {
        appStatus(app,
                  i18n::tr("没有支持定位到行的编辑器（可添加自定义应用并设置行参数）"), false,
                  true);
        return;
    }
    openWithApp(app, app.apps[static_cast<size_t>(pick)], line);
}

void openWithLastApp(App& app) {
    if (app.currentFile.empty()) return;
    const std::string last = app.config.lastApp();
    int pick = -1;
    for (size_t i = 0; i < app.apps.size(); ++i) {
        if (app.apps[i].name == last) {
            pick = static_cast<int>(i);
            break;
        }
    }
    if (pick < 0) {
        for (size_t i = 0; i < app.apps.size(); ++i) {
            if (app.apps[i].group == "user" || app.apps[i].group == "editor") {
                pick = static_cast<int>(i);
                break;
            }
        }
    }
    if (pick < 0) {
        LaunchResult res = launchDefault(app.currentFile);
        appStatus(app,
                  res.ok() ? i18n::trf("已用默认程序打开 {0}", {path::basename(app.currentFile)})
                           : (res.error.empty() ? i18n::tr("打开失败") : res.error),
                  !res.ok());
        return;
    }
    openWithApp(app, app.apps[static_cast<size_t>(pick)], app.currentLine);
}

void addCustomApp(App& app) {
    wchar_t file[MAX_PATH * 4] = {0};
    ::lstrcpyW(file, L"\0");
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = app.hwnd;
    std::wstring filter = i18n::trw("应用程序") + L"\0*.exe\0" + i18n::trw("所有文件") + L"\0*.*\0";
    ofn.lpstrFilter = filter.c_str();
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH * 4 - 1;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    ofn.lpstrTitle = i18n::trw("选择用来打开文件的应用").c_str();
    if (!::GetOpenFileNameW(&ofn)) return;
    std::string p = utf16ToUtf8(file);
    AppSpec spec;
    spec.name = path::basename(p);
    size_t dot = spec.name.find_last_of('.');
    if (dot != std::string::npos) spec.name = spec.name.substr(0, dot);
    spec.path = p;
    spec.group = "user";
    bool added = app.config.addUserApp(spec);
    app.config.save();
    if (!app.config.fallbackNote().empty()) app.configNote = app.config.fallbackNote();
    appLoadAppsAsync(app);
    appStatus(app, added ? i18n::trf("已添加自定义应用：{0}", {spec.name})
                         : i18n::trf("自定义应用已存在：{0}", {spec.name}));
}

}  // namespace

// ---------------------------------------------------------------- 对外：构建并弹出

void menuShowContextMenu(App& app, HWND /*list*/, POINT screenPt, const std::string& path,
                         long line) {
    if (path.empty()) return;
    currentMenu().clear();
    int nextId = IDM_CTX_BASE;
    HMENU menu = ::CreatePopupMenu();
    MenuBuilder b{menu, nextId};

    size_t idx = app.indexOf(path);
    const FileHit* hit = idx == static_cast<size_t>(-1) ? nullptr : &app.hits[idx];
    long occ = hit ? hit->occurrences : 0;

    b.item(act("", path::basename(path), "", false));
    b.item(act("", occ > 0 ? i18n::trf("匹配 {0} 处", {fmtInt(occ)})
                          : i18n::tr("（无匹配计数）"),
             "", false));
    b.sep();

    // ---- 打开方式 ----
    std::vector<int> user, editors, others, registered;
    for (size_t i = 0; i < app.apps.size(); ++i) {
        const std::string& g = app.apps[i].group;
        if (g == "user") user.push_back(static_cast<int>(i));
        else if (g == "editor") editors.push_back(static_cast<int>(i));
        else if (g == "other") others.push_back(static_cast<int>(i));
        else if (g == "registered") registered.push_back(static_cast<int>(i));
    }
    HMENU openSub = b.submenu(i18n::tr("打开方式"));
    MenuBuilder ob{openSub, nextId};
    auto appItem = [&](int i) {
        const AppSpec& s = app.apps[static_cast<size_t>(i)];
        bool canLocate = s.supportsLine() && line > 0;
        // 内置应用名/备注以中文原文保存（同时是 i18n 键），显示时才翻译。
        MenuAction a =
            act(kActOpenSpec, i18n::tr(s.name.c_str()),
                canLocate ? i18n::tr("定位到行") : i18n::tr(s.note.c_str()));
        a.appIndex = i;
        ob.item(a);
    };
    for (size_t i = 0; i < user.size(); ++i) appItem(user[i]);
    if (!user.empty()) ob.sep();
    for (size_t i = 0; i < editors.size(); ++i) appItem(editors[i]);
    if (!others.empty()) {
        ob.sep();
        for (size_t i = 0; i < others.size(); ++i) appItem(others[i]);
    }
    const std::string last = app.config.lastApp();
    int lastIdx = -1;
    for (size_t i = 0; i < app.apps.size(); ++i)
        if (app.apps[i].name == last) lastIdx = static_cast<int>(i);
    if (lastIdx >= 0) {
        // "上次使用"插到最前：先记下已建项，重建顺序麻烦，这里用一条置顶项代替
        MenuAction a = act(kActOpenSpec, i18n::trf("上次使用：{0}", {i18n::tr(last.c_str())}),
                           i18n::tr("最近使用"));
        a.appIndex = lastIdx;
        // 插到子菜单开头
        MENUITEMINFOW mi{};
        mi.cbSize = sizeof(mi);
        mi.fMask = MIIM_ID | MIIM_STATE | MIIM_FTYPE;
        mi.fType = MFT_OWNERDRAW;
        mi.wID = static_cast<UINT>(nextId);
        ::InsertMenuItemW(openSub, 0, TRUE, &mi);
        currentMenu().insert(currentMenu().end(), a);
        ++nextId;
    }
    if (!registered.empty()) {
        int limit = static_cast<int>(registered.size()) < 30 ? static_cast<int>(registered.size()) : 30;
        HMENU more = ob.submenu(i18n::trf("更多已注册应用 ({0})", {fmtInt(limit)}));
        MenuBuilder mb{more, nextId};
        for (int i = 0; i < limit; ++i) {
            const AppSpec& s = app.apps[static_cast<size_t>(registered[static_cast<size_t>(i)])];
            MenuAction a =
                act(kActOpenSpec, i18n::tr(s.name.c_str()),
                    s.supportsLine() && line > 0 ? i18n::tr("定位到行") : i18n::tr(s.note.c_str()));
            a.appIndex = registered[static_cast<size_t>(i)];
            mb.item(a);
        }
    }
    ob.sep();
    ob.item(act(kActOpenAs, i18n::tr("选择其他应用…（系统对话框）")));
    ob.item(act(kActAddApp, i18n::tr("添加自定义应用…")));
    if (!user.empty()) {
        HMENU rm = ob.submenu(i18n::tr("移除自定义应用"));
        MenuBuilder rb{rm, nextId};
        for (size_t i = 0; i < user.size(); ++i) {
            const AppSpec& s = app.apps[static_cast<size_t>(user[i])];
            MenuAction a = act(kActRemoveApp, i18n::tr(s.name.c_str()));
            a.payloadStr = s.name;
            rb.item(a);
        }
    }
    if (app.apps.empty())
        ob.item(act("", i18n::tr("（未发现已安装应用，可在下方选择其他应用）"), "", false));

    b.item(act(kActOpenDefault, i18n::tr("用默认程序打开"), "Enter"));
    if (line > 0)
        b.item(act(kActLocate, i18n::trf("打开并定位到第 {0} 行", {fmtInt(line)}),
                   "Ctrl+Enter"));
    b.sep();
    b.item(act(kActCopyPath, i18n::tr("复制文件路径"), "Ctrl+Shift+C"));
    b.item(act(kActCopyName, i18n::tr("复制文件名")));
    if (line > 0)
        b.item(act(kActCopyLine, i18n::trf("复制第 {0} 行文本", {fmtInt(line)})));
    if (occ > 0) b.item(act(kActCopyAll, i18n::tr("复制本文件全部匹配结果")));
    b.sep();
    b.item(act(kActReveal, i18n::tr("在资源管理器中显示"), "Ctrl+Alt+E"));
    b.item(act(kActTerminal, i18n::tr("在此目录打开终端")));

    if (!menuFont()) menuFont() = app.fontUI;
    for (size_t i = 0; i < currentMenu().size(); ++i) {
        const MenuAction& m = currentMenu()[i];
        debugLog("  menu id=" + std::to_string(IDM_CTX_BASE + static_cast<int>(i)) + " action=" +
                 m.action + " label=" + m.label + " appIndex=" + std::to_string(m.appIndex));
    }
    ::SetForegroundWindow(app.hwnd);
    int chosen = ::TrackPopupMenu(menu, TPM_LEFTALIGN | TPM_RETURNCMD | TPM_NONOTIFY |
                                      TPM_RIGHTBUTTON,
                                  screenPt.x, screenPt.y, 0, app.hwnd, nullptr);
    ::DestroyMenu(menu);
    debugLog("context menu: chosen=" + std::to_string(chosen) + " items=" +
             std::to_string(static_cast<int>(currentMenu().size())));
    if (chosen <= 0) return;
    int slot = chosen - IDM_CTX_BASE;
    if (slot < 0 || slot >= static_cast<int>(currentMenu().size())) return;
    MenuAction picked = currentMenu()[static_cast<size_t>(slot)];
    debugLog("context menu picked: action=" + picked.action + " label=" + picked.label +
             " appIndex=" + std::to_string(picked.appIndex));
    picked.payloadInt = static_cast<int>(line);
    menuRunAction(app, picked);
}

void menuRunAction(App& app, const MenuAction& a) {
    const std::string& path = app.currentFile;
    long line = a.payloadInt > 0 ? a.payloadInt : app.currentLine;
    if (path.empty() && a.action != kActAddApp) {
        appStatus(app, i18n::tr("没有选中文件"), false, true);
        return;
    }
    if (a.action == kActOpenSpec && a.appIndex >= 0 &&
        a.appIndex < static_cast<int>(app.apps.size())) {
        openWithApp(app, app.apps[static_cast<size_t>(a.appIndex)], line);
    } else if (a.action == kActOpenDefault) {
        LaunchResult res = launchDefault(path);
        appStatus(app,
                  res.ok() ? i18n::trf("已用默认程序打开 {0}", {path::basename(path)})
                           : (res.error.empty() ? i18n::tr("打开失败") : res.error),
                  !res.ok());
    } else if (a.action == kActOpenAs) {
        LaunchResult res = launchOpenAsDialog(path);
        if (!res.ok())
            appStatus(app, res.error.empty() ? i18n::tr("无法打开系统对话框") : res.error, true);
    } else if (a.action == kActLocate) {
        locateLine(app, line);
    } else if (a.action == kActReveal) {
        launchReveal(path);
    } else if (a.action == kActTerminal) {
        launchTerminal(path::dirname(path));
    } else if (a.action == kActCopyPath) {
        appCopyClipboard(app.hwnd, path);
        appStatus(app, i18n::trf("已复制文件路径（{0} 字符）",
                                 {fmtInt(static_cast<int64_t>(path.size()))}));
    } else if (a.action == kActCopyName) {
        appCopyClipboard(app.hwnd, path::basename(path));
        appStatus(app, i18n::tr("已复制文件名"));
    } else if (a.action == kActCopyLine) {
        copyLineText(app, path, line);
    } else if (a.action == kActCopyAll) {
        copyAllMatches(app, path);
    } else if (a.action == kActAddApp) {
        addCustomApp(app);
    } else if (a.action == kActRemoveApp) {
        if (app.config.removeUserApp(a.payloadStr)) {
            app.config.save();
            appLoadAppsAsync(app);
            appStatus(app, i18n::trf("已移除自定义应用：{0}", {a.payloadStr}));
        }
    }
}

// ---------------------------------------------------------------- 自绘

void menuOpenWithLastApp(App& app) { openWithLastApp(app); }

void menuMeasureItem(MEASUREITEMSTRUCT* mis) {
    if (mis->itemID < IDM_CTX_BASE) return;
    size_t slot = static_cast<size_t>(mis->itemID - IDM_CTX_BASE);
    if (slot >= currentMenu().size()) return;
    const MenuAction& a = currentMenu()[slot];
    HDC dc = ::GetDC(nullptr);
    HFONT old = nullptr;
    if (menuFont()) old = static_cast<HFONT>(::SelectObject(dc, menuFont()));
    SIZE label{};
    SIZE accel{};
    std::wstring lw = utf8ToUtf16(a.label);
    std::wstring aw = utf8ToUtf16(a.accel);
    if (!lw.empty()) ::GetTextExtentPoint32W(dc, lw.c_str(), static_cast<int>(lw.size()), &label);
    if (!aw.empty()) ::GetTextExtentPoint32W(dc, aw.c_str(), static_cast<int>(aw.size()), &accel);
    if (old) ::SelectObject(dc, old);
    ::ReleaseDC(nullptr, dc);
    mis->itemWidth = 28 + label.cx + (accel.cx > 0 ? accel.cx + 32 : 0) + 20;
    mis->itemHeight = (label.cy > 0 ? label.cy : 16) + 8;
}

void menuDrawItem(const DRAWITEMSTRUCT* dis) {
    if (dis->itemID < IDM_CTX_BASE) return;
    size_t slot = static_cast<size_t>(dis->itemID - IDM_CTX_BASE);
    if (slot >= currentMenu().size()) return;
    const MenuAction& a = currentMenu()[slot];
    HDC dc = dis->hDC;
    RECT rc = dis->rcItem;
    bool selected = (dis->itemState & ODS_SELECTED) != 0;
    bool disabled = (dis->itemState & ODS_DISABLED) != 0;

    COLORREF bg = selected ? color::kTreeSel : GetSysColor(COLOR_MENU);
    COLORREF fg = disabled ? GetSysColor(COLOR_GRAYTEXT) : color::kText;
    HBRUSH bgBrush = ::CreateSolidBrush(bg);
    ::FillRect(dc, &rc, bgBrush);
    ::DeleteObject(bgBrush);

    HFONT old = nullptr;
    if (menuFont()) old = static_cast<HFONT>(::SelectObject(dc, menuFont()));
    // 左侧留出勾选/图标位
    RECT text = rc;
    text.left += 28;
    text.right -= 8;
    std::wstring lw = utf8ToUtf16(a.label);
    if (!a.accel.empty()) {
        std::wstring aw = utf8ToUtf16(a.accel);
        SIZE acc{};
        ::GetTextExtentPoint32W(dc, aw.c_str(), static_cast<int>(aw.size()), &acc);
        RECT accRect = text;
        accRect.left = accRect.right - acc.cx;
        UINT prev = ::SetBkMode(dc, TRANSPARENT);
        ::SetTextColor(dc, disabled ? GetSysColor(COLOR_GRAYTEXT) : color::kMuted);
        ::DrawTextW(dc, aw.c_str(), -1, &accRect, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
        text.right -= (acc.cx + 24);
        ::SetTextColor(dc, fg);
        ::DrawTextW(dc, lw.c_str(), -1, &text, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        ::SetBkMode(dc, prev);
    } else {
        UINT prev = ::SetBkMode(dc, TRANSPARENT);
        ::SetTextColor(dc, fg);
        ::DrawTextW(dc, lw.c_str(), -1, &text, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        ::SetBkMode(dc, prev);
    }
    if (old) ::SelectObject(dc, old);
}

}  // namespace gui
}  // namespace sf

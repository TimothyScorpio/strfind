// sf_gui_preview.cpp —— 上下文预览（R3）：RichEdit 渲染 ±N 行、行号槽、匹配黄底高亮。
//
// 渲染结构与 strfind/ui/main_window.py 的 _render_preview 一致：
//   标题行（路径 · 编码 · 总行数 · 显示范围 · 匹配统计）
//   ⋯ 上方省略 N 行
//   行号右对齐 6 位 + 内容（命中行浅绿底，匹配子串黄底加粗）
//   ⋯ 下方省略 N 行
//
// 上色做法：先把整段文本按样式切成片段，一次性写进 RichEdit，
// 再对每个片段 EM_EXSETSEL + EM_SETCHARFORMAT(SCF_SELECTION)。21 行预览大约
// 60 次消息，比每字符一次消息快两个数量级。
#include "sf_gui_internal.h"
#include "sf_i18n.h"

#include <richedit.h>

#include <string.h>

#include <string>
#include <utility>
#include <vector>

#include "sf_regex.h"
#include "sf_util.h"

namespace sf {
namespace gui {
namespace {

enum Style {
    kPlain = 0, kHead, kSep, kLineNo, kCtx, kHitText, kMark, kWarn, kStyleCount
};

struct Piece {
    std::wstring text;
    Style style;
};

void applyStyle(CHARFORMAT2W& cf, Style s) {
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_COLOR | CFM_FACE | CFM_SIZE | CFM_BOLD | CFM_BACKCOLOR;
    cf.yHeight = 11 * 1440 / 72;  // 11pt → twips
    cf.dwEffects = 0;
    ::lstrcpyW(cf.szFaceName, L"Consolas");
    cf.crBackColor = color::kCodeBg;
    cf.crTextColor = color::kText;
    switch (s) {
        case kHead:
            cf.crTextColor = color::kText;
            cf.crBackColor = color::kCodeHeadBg;
            break;
        case kSep:
            cf.crTextColor = color::kCodeSep;
            break;
        case kLineNo:
            cf.crTextColor = color::kCodeLineNo;
            break;
        case kCtx:
            cf.crTextColor = color::kCodeCtx;
            break;
        case kHitText:
            cf.crTextColor = color::kCodeCtx;
            cf.crBackColor = color::kCodeHit;
            break;
        case kMark:
            cf.crTextColor = RGB(0x24, 0x17, 0x00);
            cf.crBackColor = color::kCodeMatch;
            cf.dwEffects = CFE_BOLD;
            break;
        case kWarn:
            cf.crTextColor = color::kDanger;
            break;
        default:
            break;
    }
}

std::wstring u32ToUtf16(const std::u32string& s) { return utf8ToUtf16(u32ToUtf8(s)); }

// 取 u32 片段 [a,b) 并转成 UTF-16
std::wstring u32Slice16(const std::u32string& s, size_t a, size_t b) {
    if (a > s.size()) a = s.size();
    if (b > s.size()) b = s.size();
    if (b < a) b = a;
    return u32ToUtf16(s.substr(a, b - a));
}

std::wstring padLeft(long v, int width) {
    std::wstring s = utf8ToUtf16(fmtInt(v));
    while (static_cast<int>(s.size()) < width) s = L" " + s;
    return s;
}

}  // namespace

void previewClear(App& app, const std::wstring& tip) {
    if (!app.preview) return;
    app.previewMap.clear();
    ::SendMessageW(app.preview, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(tip.c_str()));
}

void previewRender(App& app, const text::Window& win, const FileHit* hit, const Matcher& matcher,
                   int centerLine) {
    if (!app.preview) return;
    app.previewMap.clear();

    std::vector<Piece> pieces;
    auto add = [&pieces](const std::wstring& t, Style s) {
        if (t.empty()) return;
        if (!pieces.empty() && pieces.back().style == s) pieces.back().text += t;
        else {
            Piece p;
            p.text = t;
            p.style = s;
            pieces.push_back(p);
        }
    };

    long occ = hit ? hit->occurrences : 0;
    long linesHit = hit ? hit->hitLines() : 0;
    std::wstring head = utf8ToUtf16(win.path) +
                        i18n::trfw("\n  编码 {0} · 共 {1} 行 · 显示 {2}-{3} · 匹配 {4} 处 / {5} 行",
                                   {win.encoding.empty() ? std::string("?") : win.encoding,
                                    fmtInt(win.totalLines), fmtInt(win.firstLine),
                                    fmtInt(win.lastLine), fmtInt(occ), fmtInt(linesHit)});
    if (win.truncated) head += i18n::trw("  ⚠ 文件过大，仅读取开头");
    add(head + L"\n", kHead);

    if (!win.error.empty()) {
        add(L"\n  ⚠ " + utf8ToUtf16(win.error) + L"\n", kWarn);
    } else if (win.firstLine > 1) {
        add(i18n::trfw("  ⋯ 上方省略 {0} 行\n", {fmtInt(win.firstLine - 1)}), kSep);
    }

    for (size_t i = 0; i < win.lines.size(); ++i) {
        long no = win.lines[i].first;
        const std::string& lineText = win.lines[i].second;

        LONG lineStart = 0;
        for (size_t k = 0; k < pieces.size(); ++k)
            lineStart += static_cast<LONG>(pieces[k].text.size());
        app.previewMap.push_back(std::make_pair(lineStart, no));

        add(padLeft(no, 6) + L"  ", kLineNo);
        bool isCenter = (no == centerLine);
        if (isCenter && !matcher.empty()) {
            // 用窗口里显示的文本重新匹配一次，保证高亮区间与所见内容一致（同 Python）
            std::u32string u = utf8ToU32(lineText);
            std::vector<std::pair<size_t, size_t> > spans;
            matcher.finditer(u, [&](size_t a, size_t b) {
                spans.push_back(std::make_pair(a, b));
            });
            size_t pos = 0;
            for (size_t k = 0; k < spans.size(); ++k) {
                size_t a = spans[k].first > pos ? spans[k].first : pos;
                size_t b = spans[k].second < u.size() ? spans[k].second : u.size();
                if (a > pos) add(u32Slice16(u, pos, a), kHitText);
                std::wstring piece = u32Slice16(u, a, b);
                add(piece.empty() ? L"∅" : piece, kMark);
                pos = b;
            }
            if (pos < u.size()) add(u32Slice16(u, pos, u.size()), kHitText);
        } else {
            add(utf8ToUtf16(lineText), kCtx);
        }
        add(L"\n", kPlain);
    }

    if (win.error.empty() && win.lastLine < win.totalLines)
        add(i18n::trfw("  ⋯ 下方省略 {0} 行\n", {fmtInt(win.totalLines - win.lastLine)}), kSep);

    std::wstring all;
    std::vector<std::pair<LONG, LONG> > ranges;
    for (size_t i = 0; i < pieces.size(); ++i) {
        LONG a = static_cast<LONG>(all.size());
        all += pieces[i].text;
        ranges.push_back(std::make_pair(a, static_cast<LONG>(all.size())));
    }

    ::SendMessageW(app.preview, WM_SETREDRAW, FALSE, 0);

    SETTEXTEX ins{};
    ins.flags = ST_DEFAULT;  // 先清空再插入
    ins.codepage = 1200;  // CP_UNICODE（richedit.h 不一定导出该宏）
    ::SendMessageW(app.preview, EM_SETTEXTEX, reinterpret_cast<WPARAM>(&ins),
                   reinterpret_cast<LPARAM>(all.c_str()));

    for (size_t i = 0; i < pieces.size(); ++i) {
        if (ranges[i].first >= ranges[i].second) continue;
        CHARRANGE r{};
        r.cpMin = ranges[i].first;
        r.cpMax = ranges[i].second;
        ::SendMessageW(app.preview, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&r));
        CHARFORMAT2W cf;
        memset(&cf, 0, sizeof(cf));
        applyStyle(cf, pieces[i].style);
        ::SendMessageW(app.preview, EM_SETCHARFORMAT, SCF_SELECTION,
                       reinterpret_cast<LPARAM>(&cf));
    }

    CHARRANGE top{};
    top.cpMin = 0;
    top.cpMax = 0;
    ::SendMessageW(app.preview, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&top));
    ::SendMessageW(app.preview, EM_SCROLLCARET, 0, 0);
    ::SendMessageW(app.preview, WM_SETREDRAW, TRUE, 0);
    ::InvalidateRect(app.preview, nullptr, TRUE);
}

void previewCopySelection(App& app) {
    if (!app.preview) return;
    CHARRANGE sel{};
    ::SendMessageW(app.preview, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&sel));
    if (sel.cpMin >= sel.cpMax) return;
    int chars = static_cast<int>(sel.cpMax - sel.cpMin) + 1;
    std::wstring text(static_cast<size_t>(chars), 0);
    GETTEXTEX gt{};
    gt.cb = static_cast<DWORD>(text.size() * sizeof(wchar_t));
    gt.flags = GT_SELECTION;
    gt.codepage = 1200;  // CP_UNICODE
    ::SendMessageW(app.preview, EM_GETTEXTEX, reinterpret_cast<WPARAM>(&gt),
                   reinterpret_cast<LPARAM>(&text[0]));
    text.resize(::wcslen(text.c_str()));
    appCopyClipboard(app.hwnd, utf16ToUtf8(text));
}

}  // namespace gui
}  // namespace sf

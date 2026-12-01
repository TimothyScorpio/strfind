// sf_i18n.cpp -- translation table for sf_i18n.h.
#include "sf_i18n.h"

#include <cstring>

#include "sf_util.h"

namespace sf {
namespace i18n {

namespace {

Language gLang = Language::ZhCN;

struct Entry {
    const char* zh;
    const char* en;
    const char* ja;
    const char* ko;
    const char* tw;
};

// Keep the Chinese text identical to the string at the call site.
const Entry kEntries[] = {
    // ---- window / controls ----
    {"StrFind 字符串查找", "StrFind String Search", "StrFind 文字列検索", "StrFind 문자열 검색",
     "StrFind 字串搜尋"},
    {"目录:", "Folder:", "フォルダー:", "폴더:", "資料夾:"},
    {"字符串:", "String:", "文字列:", "문자열:", "字串:"},
    {"浏览…", "Browse…", "参照…", "찾아보기…", "瀏覽…"},
    {"历史 ▾", "History ▾", "履歴 ▾", "기록 ▾", "歷史 ▾"},
    {"区分大小写", "Case sensitive", "大文字/小文字", "대/소문자 구분", "區分大小寫"},
    {"全词", "Whole word", "単語単位", "단어 단위", "全字"},
    {"正则", "Regex", "正規表現", "정규식", "正規表示式"},
    {"上下", "Context", "前後", "전후", "前後"},
    {"行预览", "lines", "行", "줄", "行預覽"},
    {"搜索 (F5)", "Search (F5)", "検索 (F5)", "검색 (F5)", "搜尋 (F5)"},
    {"停止", "Stop", "停止", "중지", "停止"},
    {"仅包含:", "Include:", "含む:", "포함:", "僅包含:"},
    {"排除文件:", "Exclude:", "除外:", "제외:", "排除檔案:"},
    {"递归子目录", "Recursive", "サブフォルダー", "하위 폴더", "遞迴子資料夾"},
    {"跳过二进制", "Skip binary", "バイナリ除外", "이진 파일 제외", "略過二進位"},
    {"匹配的文件", "Matching files", "一致ファイル", "일치 파일", "符合的檔案"},
    {"文件", "File", "ファイル", "파일", "檔案"},
    {"匹配数", "Matches", "一致数", "일치 수", "符合數"},
    {"命中行", "Lines", "一致行", "일치 줄", "符合行"},
    {"所在目录", "Folder", "フォルダー", "폴더", "資料夾"},
    {"匹配位置（双击打开 / 右键更多）", "Matches (double-click / right-click)",
     "一致位置（ダブルクリック / 右クリック）", "일치 위치(더블클릭/우클릭)",
     "符合位置（雙擊 / 右鍵）"},
    {"行号", "Line", "行", "줄", "行號"},
    {"次数", "Count", "回数", "횟수", "次數"},
    {"行内容", "Content", "内容", "내용", "行內容"},
    {"上下文预览", "Context preview", "前後プレビュー", "문맥 미리보기", "內容預覽"},
    {"选择一个匹配以查看上下文", "Select a match to preview its context",
     "一致箇所を選ぶと前後を表示します", "일치 항목을 선택하면 문맥을 표시합니다",
     "選擇符合項以預覽內容"},
    {"选择搜索目录", "Choose search folder", "検索フォルダーの選択", "검색 폴더 선택",
     "選擇搜尋資料夾"},

    // ---- status / progress ----
    {"就绪", "Ready", "準備完了", "준비", "就緒"},
    {"准备中…", "Preparing…", "準備中…", "준비 중…", "準備中…"},
    {"扫描中… {0} 个文件 · {1} 个匹配 · {2} 处 · {3} MB · {4}s",
     "Scanning… {0} files · {1} matches · {2} hits · {3} MB · {4}s",
     "スキャン中… {0} ファイル · {1} 一致 · {2} 箇所 · {3} MB · {4}s",
     "검사 중… {0}개 파일 · {1}개 일치 · {2}곳 · {3} MB · {4}s",
     "掃描中… {0} 個檔案 · {1} 個符合 · {2} 處 · {3} MB · {4}s"},
    {"完成：{0} 个文件匹配 · {1} 处 · {2} 行 · 扫描 {3} 个文件 · {4}s",
     "Done: {0} files matched · {1} hits · {2} lines · scanned {3} files · {4}s",
     "完了：{0} ファイル一致 · {1} 箇所 · {2} 行 · {3} ファイル走査 · {4}s",
     "완료: {0}개 파일 일치 · {1}곳 · {2}줄 · {3}개 파일 검사 · {4}s",
     "完成：{0} 個檔案符合 · {1} 處 · {2} 行 · 掃描 {3} 個檔案 · {4} 秒"},
    {" · 警告 {0}", " · warnings {0}", " · 警告 {0}", " · 경고 {0}", " · 警告 {0}"},
    {" · 跳过 {0}", " · skipped {0}", " · スキップ {0}", " · 건너뜀 {0}", " · 略過 {0}"},
    {" · 已停止", " · stopped", " · 停止しました", " · 중지됨", " · 已停止"},
    {"正在搜索：{0} …", "Searching: {0} …", "検索中：{0} …", "검색 중: {0} …",
     "正在搜尋：{0} …"},
    {"正在停止…", "Stopping…", "停止中…", "중지 중…", "正在停止…"},
    {"未找到匹配（已扫描 {0} 个文件）", "No matches (scanned {0} files)",
     "一致なし（{0} ファイル走査）", "일치 없음({0}개 파일 검사)",
     "未找到符合項（已掃描 {0} 個檔案）"},
    {"StrFind — 搜索 '{0}' @ {1}", "StrFind — searching '{0}' in {1}",
     "StrFind — '{0}' を {1} で検索", "StrFind — '{0}' 검색: {1}",
     "StrFind — 搜尋 '{0}' @ {1}"},
    {"StrFind — {0} 个文件 / {1} 处匹配", "StrFind — {0} files / {1} matches",
     "StrFind — {0} ファイル / {1} 一致", "StrFind — {0}개 파일 / {1}개 일치",
     "StrFind — {0} 個檔案 / {1} 處符合"},

    // ---- preview ----
    {"\r\n  编码 {0} · 共 {1} 行 · 显示 {2}-{3} · 匹配 {4} 处 / {5} 行",
     "\r\n  Encoding {0} · {1} lines · showing {2}-{3} · {4} matches / {5} lines",
     "\r\n  エンコード {0} · 全 {1} 行 · 表示 {2}-{3} · 一致 {4} 箇所 / {5} 行",
     "\r\n  인코딩 {0} · 총 {1}줄 · 표시 {2}-{3} · 일치 {4}곳 / {5}줄",
     "\r\n  編碼 {0} · 共 {1} 行 · 顯示 {2}-{3} · 符合 {4} 處 / {5} 行"},
    {"  ⚠ 文件过大，仅读取开头", "  ⚠ File too large; only the beginning was read",
     "  ⚠ ファイルが大きすぎるため冒頭のみ読み込み", "  ⚠ 파일이 너무 커서 앞부분만 읽음",
     "  ⚠ 檔案過大，僅讀取開頭"},
    {"  ⋯ 上方省略 {0} 行\r\n", "  ⋯ {0} lines above omitted\r\n",
     "  ⋯ 上に {0} 行省略\r\n", "  ⋯ 위 {0}줄 생략\r\n", "  ⋯ 上方省略 {0} 行\r\n"},
    {"  ⋯ 下方省略 {0} 行\r\n", "  ⋯ {0} lines below omitted\r\n",
     "  ⋯ 下に {0} 行省略\r\n", "  ⋯ 아래 {0}줄 생략\r\n", "  ⋯ 下方省略 {0} 行\r\n"},
    {"…  匹配过多，仅列出前 {0} 行（总计 {1} 处）",
     "… too many matches; showing the first {0} lines ({1} hits total)",
     "… 一致が多すぎるため先頭 {0} 行のみ表示（合計 {1} 箇所）",
     "… 일치 항목이 너무 많아 처음 {0}줄만 표시(총 {1}곳)",
     "…  符合過多，僅列出前 {0} 行（總計 {1} 處）"},
    {"{0}   匹配 {1} 处 / {2} 行   编码 {3}", "{0}   {1} matches / {2} lines   {3}",
     "{0}   一致 {1} 箇所 / {2} 行   エンコード {3}", "{0}   일치 {1}곳 / {2}줄   {3}",
     "{0}   符合 {1} 處 / {2} 行   編碼 {3}"},

    // ---- menus ----
    {"（暂无历史目录）", "(no recent folders)", "（履歴なし）", "(최근 폴더 없음)",
     "（暫無歷史目錄）"},
    {"清空历史", "Clear history", "履歴を消去", "기록 지우기", "清除歷史"},
    {"已清空历史目录", "Recent folders cleared", "履歴を削除しました", "최근 폴더를 지웠습니다",
     "已清除歷史目錄"},
    {"选择目录…\tCtrl+O", "Choose folder…\tCtrl+O", "フォルダーを選択…\tCtrl+O",
     "폴더 선택…\tCtrl+O", "選擇目錄…\tCtrl+O"},
    {"最近目录", "Recent folders", "最近のフォルダー", "최근 폴더", "最近目錄"},
    {"复制当前文件路径\tCtrl+Shift+C", "Copy current file path\tCtrl+Shift+C",
     "現在のファイルパスをコピー\tCtrl+Shift+C", "현재 파일 경로 복사\tCtrl+Shift+C",
     "複製目前檔案路徑\tCtrl+Shift+C"},
    {"退出\tAlt+F4", "Exit\tAlt+F4", "終了\tAlt+F4", "종료\tAlt+F4", "結束\tAlt+F4"},
    {"文件", "File", "ファイル", "파일", "檔案"},
    {"使用说明", "How to use", "使い方", "사용 방법", "使用說明"},
    {"关于 StrFind", "About StrFind", "StrFind について", "StrFind 정보", "關於 StrFind"},
    {"帮助", "Help", "ヘルプ", "도움말", "說明"},
    {"语言", "Language", "言語", "언어", "語言"},
    {"右键命中文件 → 打开方式 | Enter 预览 | Ctrl+Enter 定位到行 | Ctrl+Shift+C 复制路径",
     "Right-click a match → Open with | Enter preview | Ctrl+Enter go to line | Ctrl+Shift+C copy path",
     "一致行を右クリック → アプリで開く | Enter プレビュー | Ctrl+Enter 行へ移動 | Ctrl+Shift+C パスをコピー",
     "일치 항목 우클릭 → 연결 프로그램 | Enter 미리보기 | Ctrl+Enter 줄로 이동 | Ctrl+Shift+C 경로 복사",
     "右鍵命中檔案 → 開啟方式 | Enter 預覽 | Ctrl+Enter 定位到行 | Ctrl+Shift+C 複製路徑"},
    {"   ·  已发现 {0} 个可用打开方式", "   ·  {0} editors available",
     "   ·  {0} 個のアプリで開けます", "   ·  {0}개 앱으로 열 수 있음",
     "   ·  已發現 {0} 個可用開啟方式"},

    // ---- context menu ----
    {"打开方式", "Open with", "アプリで開く", "연결 프로그램", "開啟方式"},
    {"上次使用", "Last used", "前回使用", "마지막 사용", "上次使用"},
    {"上次使用：{0}", "Last used: {0}", "前回使用：{0}", "마지막 사용: {0}",
     "上次使用：{0}"},
    {"最近使用", "Recent", "最近", "최근", "最近使用"},
    {"更多已注册应用 ({0})", "More registered apps ({0})", "登録アプリをもっと表示 ({0})",
     "등록된 앱 더 보기 ({0})", "更多已註冊應用 ({0})"},
    {"定位到行", "Go to line", "行へ移動", "줄로 이동", "定位到行"},
    {"选择其他应用…（系统对话框）", "Choose another app… (system dialog)",
     "別のアプリを選択…（システムダイアログ）", "다른 앱 선택… (시스템 대화 상자)",
     "選擇其他應用程式…（系統對話方塊）"},
    {"添加自定义应用…", "Add custom app…", "カスタムアプリを追加…", "사용자 앱 추가…",
     "新增自訂應用程式…"},
    {"移除自定义应用", "Remove custom app", "カスタムアプリを削除", "사용자 앱 제거",
     "移除自訂應用程式"},
    {"（未发现已安装应用，可在下方选择其他应用）",
     "(No installed editors found; choose another app below)",
     "（インストール済みアプリなし。下の「別のアプリ」から選択）",
     "(설치된 앱 없음. 아래에서 다른 앱 선택)",
     "（未發現已安裝應用程式，可在下方選擇其他應用程式）"},
    {"用默认程序打开", "Open with default app", "既定のアプリで開く", "기본 앱으로 열기",
     "用預設程式開啟"},
    {"打开并定位到第 {0} 行", "Open at line {0}", "{0} 行目で開く", "{0}번째 줄에서 열기",
     "開啟並定位到第 {0} 行"},
    {"打开并定位到行", "Open at line", "行を指定して開く", "줄 지정으로 열기",
     "開啟並定位到行"},
    {"复制文件路径", "Copy file path", "ファイルパスをコピー", "파일 경로 복사",
     "複製檔案路徑"},
    {"复制文件名", "Copy file name", "ファイル名をコピー", "파일 이름 복사",
     "複製檔案名稱"},
    {"复制第 {0} 行文本", "Copy line {0} text", "{0} 行目のテキストをコピー",
     "{0}번째 줄 텍스트 복사", "複製第 {0} 行文字"},
    {"复制本文件全部匹配结果", "Copy all matches in this file",
     "このファイルの全一致結果をコピー", "이 파일의 모든 일치 결과 복사",
     "複製本檔案全部符合結果"},
    {"在资源管理器中显示", "Show in Explorer", "エクスプローラーで表示",
     "탐색기에서 표시", "在檔案總管中顯示"},
    {"在此目录打开终端", "Open terminal here", "ここでターミナルを開く",
     "여기서 터미널 열기", "在此目錄開啟終端機"},
    {"已用默认程序打开 {0}", "Opened with the default app: {0}",
     "既定のアプリで開きました：{0}", "기본 앱으로 열었습니다: {0}",
     "已用預設程式開啟 {0}"},
    {"打开失败", "Open failed", "オープン失敗", "열기 실패", "開啟失敗"},
    {"无法打开系统对话框", "Cannot open the system dialog", "システムダイアログを開けません",
     "시스템 대화 상자를 열 수 없음", "無法開啟系統對話方塊"},
    {"已复制文件路径（{0} 字符）", "Copied file path ({0} characters)",
     "ファイルパスをコピーしました（{0} 文字）", "파일 경로를 복사했습니다 ({0}자)",
     "已複製檔案路徑（{0} 個字元）"},
    {"已复制文件名", "File name copied", "ファイル名をコピーしました", "파일 이름을 복사했습니다",
     "已複製檔案名稱"},
    {"已移除自定义应用：{0}", "Custom app removed: {0}", "カスタムアプリを削除：{0}",
     "사용자 앱 제거: {0}", "已移除自訂應用程式：{0}"},
    {"已添加自定义应用：{0}", "Custom app added: {0}", "カスタムアプリを追加：{0}",
     "사용자 앱 추가: {0}", "已新增自訂應用程式：{0}"},
    {"自定义应用已存在：{0}", "Custom app already exists: {0}", "カスタムアプリは既に存在：{0}",
     "사용자 앱이 이미 있음: {0}", "自訂應用程式已存在：{0}"},
    {"选择用来打开文件的应用", "Choose an app to open the file",
     "ファイルを開くアプリを選択", "파일을 열 앱 선택", "選擇用來開啟檔案的應用程式"},
    {"已用 {0} 打开 {1}", "Opened {1} with {0}", "{0} で {1} を開きました",
     "{0}(으)로 {1} 열기", "已用 {0} 開啟 {1}"},
    {"{0} 启动失败（{1}），已改用默认程序",
     "{0} failed to start ({1}); opened with the default app",
     "{0} の起動に失敗（{1}）。既定のアプリで開きました",
     "{0} 시작 실패 ({1}); 기본 앱으로 열었습니다",
     "{0} 啟動失敗（{1}），已改用預設程式"},

    // ---- errors / tips ----
    {"请先选择搜索目录", "Select a folder first", "先にフォルダーを選択してください",
     "먼저 폴더를 선택하세요", "請先選擇搜尋目錄"},
    {"目录不存在：{0}", "Folder not found: {0}", "フォルダーがありません：{0}",
     "폴더가 없습니다: {0}", "目錄不存在：{0}"},
    {"请输入要搜索的字符串", "Enter a string to search", "検索する文字列を入力してください",
     "검색할 문자열을 입력하세요", "請輸入要搜尋的字串"},
    {"正则表达式错误：", "Regex error: ", "正規表現エラー：", "정규식 오류: ", "正規表示式錯誤："},
    {"配置文件损坏，已备份并使用默认值：{0}",
     "Config file was corrupt; backed it up and used defaults: {0}",
     "設定ファイルが壊れています。バックアップして既定値を使用：{0}",
     "설정 파일이 손상되어 백업 후 기본값 사용: {0}",
     "設定檔損壞，已備份並使用預設值：{0}"},
    {"配置已保存到备用位置 {0}（默认位置 {1} 不可写）",
     "Settings saved to fallback location {0} (default location {1} is not writable)",
     "設定を代替場所 {0} に保存しました（既定の場所 {1} は書き込み不可）",
     "설정을 대체 위치 {0}에 저장했습니다(기본 위치 {1} 쓰기 불가)",
     "設定已儲存至備用位置 {0}（預設位置 {1} 不可寫）"},
    {"配置无法保存：{0}", "Settings could not be saved: {0}", "設定を保存できません：{0}",
     "설정을 저장할 수 없음: {0}", "設定無法儲存：{0}"},
    {"读取失败：{0}", "Read failed: {0}", "読み取り失敗：{0}", "읽기 실패: {0}",
     "讀取失敗：{0}"},
    {"文件已不存在，无法预览", "The file no longer exists; cannot preview",
     "ファイルが存在しないためプレビューできません", "파일이 없어 미리보기 불가",
     "檔案已不存在，無法預覽"},
    {"没有权限读取该文件", "No permission to read this file",
     "このファイルを読み取る権限がありません", "이 파일을 읽을 권한이 없습니다",
     "沒有權限讀取該檔案"},
    {"文件为空", "The file is empty", "ファイルが空です", "빈 파일입니다", "檔案為空"},
    {"…[行已截断，共 {0} 字符]", "…[line truncated; {0} characters]",
     "…[行を切り詰めました。全 {0} 文字]", "…[줄이 잘렸습니다. 총 {0}자]",
     "…[行已截斷，共 {0} 個字元]"},
    {"没有选中文件", "No file selected", "ファイルが選択されていません",
     "선택된 파일이 없습니다", "未選擇檔案"},
    {"没有可复制的行", "Nothing to copy", "コピーする行がありません",
     "복사할 줄이 없습니다", "沒有可複製的行"},
    {"行号超出范围", "Line number out of range", "行番号が範囲外です",
     "줄 번호가 범위를 벗어났습니다", "行號超出範圍"},
    {"无法确定行号", "Cannot determine the line number", "行番号を特定できません",
     "줄 번호를 확인할 수 없음", "無法確定行號"},
    {"已复制第 {0} 行（{1} 字符）", "Copied line {0} ({1} characters)",
     "{0} 行目をコピーしました（{1} 文字）", "{0}번째 줄 복사됨({1}자)",
     "已複製第 {0} 行（{1} 個字元）"},
    {"已复制该文件全部匹配结果", "Copied all matches for this file",
     "このファイルの全一致結果をコピーしました", "이 파일의 모든 일치 결과를 복사했습니다",
     "已複製此檔案的全部符合結果"},

    // ---- about / help ----
    {"关闭", "Close", "閉じる", "닫기", "關閉"},
    {"指定目录搜索字符串，显示每个文件的匹配数量，\r\n"
     "预览匹配处上下 N 行，并可右键选择用哪个软件\r\n"
     "打开命中文件（支持定位到行）。\r\n"
     "\r\n"
     "纯原生 Win32 单文件，无运行时依赖。",
     "Search strings under a folder and see match counts per file.\r\n"
     "Preview N lines around each match, then right-click to open\r\n"
     "the file in an editor of your choice (with line jumping).\r\n"
     "\r\n"
     "Native Win32, single executable, no runtime required.",
     "フォルダー内の文字列を検索し、ファイルごとの一致数を表示。\r\n"
     "一致箇所の前後 N 行をプレビューし、右クリックで任意の\r\n"
     "エディターで開けます（行指定対応）。\r\n"
     "\r\n"
     "ネイティブ Win32・単一 exe・ランタイム不要。",
     "폴더에서 문자열을 검색하고 파일별 일치 수를 표시합니다.\r\n"
     "일치 위치의 앞뒤 N줄을 미리 보고, 마우스 오른쪽 버튼으로\r\n"
     "원하는 편집기에서 열 수 있습니다(줄 이동 지원).\r\n"
     "\r\n"
     "네이티브 Win32 단일 exe, 런타임 불필요.",
     "搜尋指定目錄中的字串，顯示每個檔案的符合數量，\r\n"
     "預覽符合處上下 N 行，並可右鍵選擇用哪個軟體\r\n"
     "開啟符合檔案（支援定位到行）。\r\n"
     "\r\n"
     "純原生 Win32 單檔，無執行階段相依性。"},
    {" · Microsoft Store 版", " · Microsoft Store edition", " · Microsoft Store 版",
     " · Microsoft Store 에디션", " · Microsoft Store 版"},
    {"本版本通过 Microsoft Store 免费提供。\r\n只在你选择的目录中读取文件，不联网、不上传任何内容。",
     "This edition is free from Microsoft Store.\r\nIt only reads files in the folder you select; no network, no uploads.",
     "この版は Microsoft Store で無料提供されています。\r\n選択したフォルダーのみを読み、ネットワーク接続や送信は行いません。",
     "이 버전은 Microsoft Store에서 무료로 제공됩니다.\r\n선택한 폴더의 파일만 읽으며 네트워크 연결이나 업로드가 없습니다.",
     "本版本透過 Microsoft Store 免費提供。\r\n只在你選擇的目錄中讀取檔案，不連網、不上傳任何內容。"},
    {"只在你选择的目录中读取文件，不联网、不上传任何内容。",
     "It only reads files in the folder you select; no network, no uploads.",
     "選択したフォルダーのみを読み、ネットワーク接続や送信は行いません。",
     "선택한 폴더의 파일만 읽으며 네트워크 연결이나 업로드가 없습니다.",
     "只在你選擇的目錄中讀取檔案，不連網、不上傳任何內容。"},
    {"1) 选择目录 → 输入字符串 → 搜索（F5）\r\n"
     "2) 左表：每个文件的匹配数 / 命中行数（点表头排序）\r\n"
     "3) 左表选文件 → 右上匹配列表 → 右下显示该处上下 N 行\r\n"
     "4) 右键命中文件：打开方式 ▸ / 选择其他应用… / 复制路径 / 资源管理器中显示\r\n"
     "5) 双击条目：用上次使用的应用打开；Ctrl+Enter：打开并定位到行\r\n"
     "6) 命令行：StrFind --cli --root DIR --query STR --json",
     "1) Choose a folder, enter a string, press Search (F5)\r\n"
     "2) Left table: match count / hit lines per file (click headers to sort)\r\n"
     "3) Select a file, then a match; the preview shows ±N lines\r\n"
     "4) Right-click a match: Open with ▸ / Choose another app… / Copy path / Show in Explorer\r\n"
     "5) Double-click: open with the last used app; Ctrl+Enter: open at the line\r\n"
     "6) CLI: StrFind --cli --root DIR --query STR --json",
     "1) フォルダー選択 → 文字列入力 → 検索（F5）\r\n"
     "2) 左表：ファイルごとの一致数 / 一致行数（ヘッダーで並べ替え）\r\n"
     "3) ファイルを選択 → 右上の一致一覧 → 右下に前後 N 行\r\n"
     "4) 一致行を右クリック：アプリで開く ▸ / 別のアプリ… / パスをコピー / エクスプローラーで表示\r\n"
     "5) ダブルクリック：前回のアプリで開く；Ctrl+Enter：行を指定して開く\r\n"
     "6) コマンドライン：StrFind --cli --root DIR --query STR --json",
     "1) 폴더 선택 → 문자열 입력 → 검색(F5)\r\n"
     "2) 왼쪽 표: 파일별 일치 수/일치 줄 수(헤더 클릭 정렬)\r\n"
     "3) 파일 선택 → 오른쪽 위 일치 목록 → 오른쪽 아래에 앞뒤 N줄\r\n"
     "4) 일치 항목 우클릭: 연결 프로그램 ▸ / 다른 앱 선택… / 경로 복사 / 탐색기에서 표시\r\n"
     "5) 더블클릭: 마지막 앱으로 열기; Ctrl+Enter: 줄 지정으로 열기\r\n"
     "6) 명령줄: StrFind --cli --root DIR --query STR --json",
     "1) 選擇目錄 → 輸入字串 → 搜尋（F5）\r\n"
     "2) 左表：每個檔案的符合數 / 符合行數（點表頭排序）\r\n"
     "3) 左表選檔案 → 右上符合清單 → 右下顯示該處上下 N 行\r\n"
     "4) 右鍵符合檔案：開啟方式 ▸ / 選擇其他應用程式… / 複製路徑 / 在檔案總管中顯示\r\n"
     "5) 雙擊項目：用上次使用的應用程式開啟；Ctrl+Enter：開啟並定位到行\r\n"
     "6) 命令列：StrFind --cli --root DIR --query STR --json"},
    {"使用说明", "How to use", "使い方", "사용 방법", "使用說明"},

    // ---- misc menu strings ----
    {"匹配 {0} 处", "{0} matches", "一致 {0} 箇所", "일치 {0}곳", "符合 {0} 處"},
    {"匹配 {0} 处 / {1} 行", "{0} matches / {1} lines", "一致 {0} 箇所 / {1} 行",
     "일치 {0}곳 / {1}줄", "符合 {0} 處 / {1} 行"},
    {"（无匹配计数）", "(count unavailable)", "（一致数なし）", "(일치 수 없음)",
     "（無符合計數）"},
    {"没有支持定位到行的编辑器（可添加自定义应用并设置行参数）",
     "No editor supports line jumps (add a custom app with line arguments)",
     "行指定に対応するエディターがありません（カスタムアプリに行引数を設定）",
     "줄 이동을 지원하는 편집기가 없습니다(사용자 앱에 줄 인수 설정)",
     "沒有支援定位到行的編輯器（可新增自訂應用程式並設定行參數）"},

    // ---- app names / opener ----
    {"应用程序", "Applications", "アプリケーション", "응용 프로그램", "應用程式"},
    {"所有文件", "All files", "すべてのファイル", "모든 파일", "所有檔案"},
    {"记事本", "Notepad", "メモ帳", "메모장", "記事本"},
    {"写字板", "WordPad", "ワードパッド", "워드패드", "WordPad"},
    {"7-Zip 文件管理器", "7-Zip File Manager", "7-Zip ファイルマネージャー",
     "7-Zip 파일 관리자", "7-Zip 檔案管理員"},
    {"自定义应用", "Custom app", "カスタムアプリ", "사용자 앱", "自訂應用程式"},
    {"不支持定位行", "No line jump", "行指定に非対応", "줄 이동 미지원", "不支援定位到行"},
    {"-n 定位行", "-n go to line", "-n 行指定", "-n 줄 지정", "-n 定位行"},
    {"--line 定位行", "--line go to line", "--line 行指定", "--line 줄 지정",
     "--line 定位行"},
    {"应用 '{0}' 既没有 path 也没有 exe", "App '{0}' has neither path nor exe",
     "アプリ '{0}' に path も exe もありません", "'{0}' 앱에 path도 exe도 없습니다",
     "應用程式 '{0}' 既沒有 path 也沒有 exe"},
    {"默认程序打开失败：{0}", "Failed to open with the default app: {0}",
     "既定のアプリで開けません：{0}", "기본 앱으로 열기 실패: {0}",
     "預設程式開啟失敗：{0}"},
    {"无法构造命令：{0}", "Cannot build the command: {0}", "コマンドを組み立てられません：{0}",
     "명령을 구성할 수 없음: {0}", "無法建構命令：{0}"},
    {"{0} 启动失败：{1}", "{0} failed to start: {1}", "{0} の起動に失敗：{1}",
     "{0} 시작 실패: {1}", "{0} 啟動失敗：{1}"},
    {"打开系统对话框失败：{0}", "Failed to open the system dialog: {0}",
     "システムダイアログを開けません：{0}", "시스템 대화 상자 열기 실패: {0}",
     "開啟系統對話方塊失敗：{0}"},

    // ---- regex engine errors (shown after "正则表达式错误：") ----
    {"code -g file:行", "code -g file:line", "code -g file:行", "code -g file:줄",
     "code -g file:行"},
    {"行", "line", "行", "줄", "行"},
    {"未闭合的括号或多余字符", "Unclosed parenthesis or trailing characters",
     "閉じていない括弧、または余分な文字", "닫히지 않은 괄호 또는 여분의 문자",
     "未閉合的括號或多餘字元"},
    {"反向引用了不存在的分组", "Backreference to a nonexistent group",
     "存在しないグループへの後方参照", "존재하지 않는 그룹에 대한 역참조",
     "反向參照了不存在的群組"},
    {"模式过于复杂", "Pattern is too complex", "パターンが複雑すぎます", "패턴이 너무 복잡합니다",
     "模式過於複雜"},
    {"字符类过多", "Too many character classes", "文字クラスが多すぎます",
     "문자 클래스가 너무 많습니다", "字元類過多"},
    {"模式嵌套过深", "Pattern nesting is too deep", "パターンの入れ子が深すぎます",
     "패턴 중첩이 너무 깊습니다", "模式巢狀過深"},
    {"内联标志不支持", "Inline flags are not supported", "インラインフラグは非対応",
     "인라인 플래그는 지원하지 않습니다", "不支援內嵌旗標"},
    {"重复次数下限大于上限", "Repetition lower bound exceeds upper bound",
     "繰り返しの下限が上限を超えています", "반복 최솟값이 최댓값보다 큽니다",
     "重複次數下限大於上限"},
    {"重复次数过大", "Repetition count is too large", "繰り返し回数が多すぎます",
     "반복 횟수가 너무 큽니다", "重複次數過大"},
    {"不支持 possessive 量词", "Possessive quantifiers are not supported",
     "possessive 量指定子は非対応", "possessive 수량자는 지원하지 않습니다",
     "不支援 possessive 量詞"},
    {"重复修饰符前面必须有内容", "A repetition modifier needs something to repeat",
     "繰り返し修飾子の前には内容が必要です", "반복 수정자 앞에는 대상이 필요합니다",
     "重複修飾詞前面必須要有內容"},
    {"正则表达式以反斜杠结尾", "Regex ends with a backslash",
     "正規表現がバックスラッシュで終わっています", "정규식이 역슬래시로 끝납니다",
     "正規表示式以反斜線結尾"},
    {"\\x 需要两位十六进制", "\\x needs two hex digits", "\\x には 2 桁の 16 進数が必要です",
     "\\x에는 16진수 두 자리가 필요합니다", "\\x 需要兩位十六進位"},
    {"\\u 需要四位十六进制", "\\u needs four hex digits", "\\u には 4 桁の 16 進数が必要です",
     "\\u에는 16진수 네 자리가 필요합니다", "\\u 需要四位十六進位"},
    {"\\U 需要八位十六进制", "\\U needs eight hex digits", "\\U には 8 桁の 16 進数が必要です",
     "\\U에는 16진수 여덟 자리가 필요합니다", "\\U 需要八位十六進位"},
    {"不支持的转义序列", "Unsupported escape sequence", "非対応のエスケープシーケンス",
     "지원하지 않는 이스케이프 시퀀스", "不支援的跳脫序列"},
    {"未闭合的字符类", "Unclosed character class", "閉じていない文字クラス",
     "닫히지 않은 문자 클래스", "未閉合的字元類"},
    {"字符类区间右端不能是类别", "A character-class range cannot end with a class",
     "文字クラスの範囲の右端にクラスは使えません", "문자 클래스 범위의 끝에 클래스를 쓸 수 없습니다",
     "字元類範圍右端不能是類別"},
    {"字符类区间左端大于右端", "Character-class range start exceeds its end",
     "文字クラスの範囲の左端が右端より大きい", "문자 클래스 범위의 시작이 끝보다 큽니다",
     "字元類範圍左端大於右端"},
    {"字符类为空", "Empty character class", "文字クラスが空です", "문자 클래스가 비어 있습니다",
     "字元類為空"},
    {"命名分组缺少 >", "Named group is missing '>'", "名前付きグループに '>' がありません",
     "이름 있는 그룹에 '>'가 없습니다", "具名群組缺少 '>'"},
    {"反向引用缺少 )", "Backreference is missing ')'", "後方参照に ')' がありません",
     "역참조에 ')'가 없습니다", "反向參照缺少 ')'"},
    {"引用了未定义的分组名", "Reference to an undefined group name",
     "未定義のグループ名が参照されています", "정의되지 않은 그룹 이름을 참조했습니다",
     "參照了未定義的群組名稱"},
    {"不支持的 (?P 形式", "Unsupported (?P form", "(?P 形式は非対応",
     "지원하지 않는 (?P 형식", "不支援的 (?P 形式"},
    {"(?# 注释缺少 )", "(?# comment is missing ')'", "(?# コメントに ')' がありません",
     "(?# 주석에 ')'가 없습니다", "(?# 註解缺少 ')'"},
    {"不支持的 (?< 形式", "Unsupported (?< form", "(?< 形式は非対応",
     "지원하지 않는 (?< 형식", "不支援的 (?< 形式"},
    {"内联标志形式不支持", "Unsupported inline-flag form", "インラインフラグの形式は非対応",
     "지원하지 않는 인라인 플래그 형식", "不支援的內嵌旗標格式"},
    {"不支持的分组语法", "Unsupported group syntax", "非対応のグループ構文",
     "지원하지 않는 그룹 구문", "不支援的群組語法"},
    {"未闭合的分组", "Unclosed group", "閉じていないグループ", "닫히지 않은 그룹",
     "未閉合的群組"},
    {"分组数量过多", "Too many groups", "グループが多すぎます", "그룹이 너무 많습니다",
     "群組數量過多"},
    {"lookbehind 要求定宽模式", "Lookbehind requires a fixed-width pattern",
     "後方参照 (lookbehind) には固定幅パターンが必要です",
     "lookbehind에는 고정 너비 패턴이 필요합니다", "lookbehind 要求固定寬度模式"},
    {"转义的十六进制位数不足", "Escaped hex digits are incomplete",
     "エスケープされた 16 進数の桁が足りません", "이스케이프된 16진수 자릿수가 부족합니다",
     "跳脫的十六進位位數不足"},
    {"请输入要搜索的内容", "Enter something to search", "検索する内容を入力してください",
     "검색할 내용을 입력하세요", "請輸入要搜尋的內容"},
};

const Entry* find(const char* zh) {
    for (const Entry& e : kEntries) {
        if (std::strcmp(e.zh, zh) == 0) return &e;
    }
    return nullptr;
}

}  // namespace

Language current() { return gLang; }

void setLanguage(Language lang) { gLang = lang; }

Language fromCode(const std::string& code) {
    std::string c = utf8Lower(code);
    if (c == "en" || c == "en-us" || c == "en-gb") return Language::En;
    if (c == "ja" || c == "jp" || c == "ja-jp") return Language::Ja;
    if (c == "ko" || c == "kr" || c == "ko-kr") return Language::Ko;
    if (c == "zh-tw" || c == "zh-hant" || c == "tw" || c == "zh-hk") return Language::ZhTW;
    return Language::ZhCN;
}

const char* code(Language lang) {
    switch (lang) {
        case Language::En: return "en";
        case Language::Ja: return "ja";
        case Language::Ko: return "ko";
        case Language::ZhTW: return "zh-TW";
        default: return "zh-CN";
    }
}

const wchar_t* nativeName(Language lang) {
    switch (lang) {
        case Language::En: return L"English";
        case Language::Ja: return L"日本語";
        case Language::Ko: return L"한국어";
        case Language::ZhTW: return L"繁體中文";
        default: return L"简体中文";
    }
}

const char* tr(const char* zh) {
    if (!zh) return "";
    const Entry* e = find(zh);
    if (!e) return zh;
    const char* out = nullptr;
    switch (gLang) {
        case Language::En: out = e->en; break;
        case Language::Ja: out = e->ja; break;
        case Language::Ko: out = e->ko; break;
        case Language::ZhTW: out = e->tw; break;
        default: out = nullptr; break;
    }
    return (out && *out) ? out : zh;
}

std::string trf(const char* zh, std::initializer_list<std::string> args) {
    std::string out = tr(zh);
    size_t index = 0;
    for (const std::string& arg : args) {
        std::string token = "{" + std::to_string(index) + "}";
        size_t pos = 0;
        for (;;) {
            pos = out.find(token, pos);
            if (pos == std::string::npos) break;
            out.replace(pos, token.size(), arg);
            pos += arg.size();
        }
        ++index;
    }
    return out;
}

std::wstring trw(const char* zh) { return utf8ToUtf16(tr(zh)); }

std::wstring trfw(const char* zh, std::initializer_list<std::string> args) {
    return utf8ToUtf16(trf(zh, args));
}

}  // namespace i18n
}  // namespace sf

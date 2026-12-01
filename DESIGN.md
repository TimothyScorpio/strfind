# StrFind —— 桌面字符串查找工具 设计文档

版本：1.0 ｜ 平台：Windows 10/11（核心引擎跨平台）｜ 技术栈：Python 3.10+ / Tkinter 8.6（零第三方依赖）

---

## 1. 需求

### 1.1 明确需求（用户提出）

| 编号 | 需求 | 落地设计 |
|---|---|---|
| R1 | 可以指定目录 | 顶部目录输入框 + `浏览…`（`filedialog.askdirectory`）+ 历史目录记忆；支持拖放路径粘贴 |
| R2 | 搜索指定的字符串 | 搜索框 + 4 种匹配语义：字面量 / 忽略大小写 / 全词 / 正则；支持 `*.py,*.md` 包含与排除过滤器 |
| R3 | 预览匹配字符串上下 10 行内容 | 右下预览面板，默认 ±10 行（可调 0–200），带行号、匹配处黄底高亮、命中行左侧标记 |
| R4 | 匹配文件中字符串匹配的数量 | 文件列表 `匹配数`（出现次数）与 `命中行`（行数）两列；状态栏汇总总出现次数；每行还有本行出现次数 `×N` |
| R5 | 右键选中匹配文件，指定用什么软件打开 | 右键菜单 `打开方式 ▸`：常用编辑器自动发现 + 系统"打开方式"对话框 + 自定义 exe（持久化）；支持打开并定位到行 |

### 1.2 隐含需求（工程判断，全部实现）

- 大目录不卡死 UI：**后台多线程扫描 + 结果流式呈现 + 可随时取消**。
- 中文 Windows 场景：GBK/GB18030/UTF-8/UTF-16 自动识别，不乱码。
- 不把二进制/超大文件当文本处理：NUL 探测 + 体积上限 + 跳过 `.git`/`node_modules`。
- 可复用、可自动化：同一引擎提供 **CLI（`--cli`）无界面模式**，输出 text/json，便于脚本与 CI 验证。
- 记忆用户习惯：目录、搜索词、选项、自定义应用写入配置文件。

### 1.3 非目标（明确不做）

- 不做跨文件"查找替换"（避免误改文件）；只做只读搜索。
- 不做插件系统 / 多标签工程。
- 不做 Unix 平台右键"打开方式"（核心引擎跨平台，GUI 打开方式针对 Windows 注册表）。

---

## 2. 总体架构

```
┌────────────────────────── UI 层 (tkinter) ──────────────────────────┐
│  MainWindow                                                         │
│   ├─ SearchBar      目录 / 关键字 / 匹配选项 / 过滤器 / 上下文行数     │
│   ├─ FileTree       ttk.Treeview：文件 · 匹配数 · 命中行 · 路径       │
│   ├─ HitList        ttk.Treeview：行号 · 本行次数 · 行摘要            │
│   ├─ PreviewPane    tk.Text：±N 行上下文，行号槽 + 高亮标签           │
│   ├─ ContextMenu    右键菜单：打开方式 ▸ / 复制 / 资源管理器定位       │
│   └─ StatusBar      扫描进度 · 文件数 · 匹配数 · 用时 · 错误数         │
└───────────────────────────────┬─────────────────────────────────────┘
                        events  │  (queue.Queue + root.after 轮询)
                                │  commands (search/cancel/open)
┌───────────────────────────────▼─────────────────────────────────────┐
│  引擎层  engine.SearchEngine                                        │
│   ├─ walk_files()      os.walk 遍历 + 目录/体积/glob 过滤            │
│   ├─ ThreadPool        N 个 worker 并行搜索单文件                     │
│   ├─ search_file()     解码 → 逐行匹配 → FileHit(行号/次数/跨度)      │
│   ├─ FileTextCache     LRU：预览时按行号窗口懒读取，避免整文件常驻内存  │
│   └─ cancel Event      协作式取消                                    │
├─────────────────────────────────────────────────────────────────────┤
│  支撑层                                                             │
│   ├─ textutil.py  二进制探测 / BOM+编码候选解码 / read_window 行窗口   │
│   ├─ opener.py    Windows 应用发现(App Paths 注册表+PATH+常见目录)、   │
│   │               命令模板({file}/{line})、OpenAs_RunDLL、startfile  │
│   ├─ config.py    %APPDATA%\StrFind\config.json 读写（原子写）        │
│   └─ models.py    SearchOptions / LineHit / FileHit / SearchStats    │
└─────────────────────────────────────────────────────────────────────┘
```

分层原则：**引擎层不 import tkinter**，UI 层不含匹配算法。CLI 与 GUI 共用同一 `SearchEngine`，因此引擎的测试即等于 GUI 功能测试的地基。

### 2.1 目录结构

```
strfind/
├─ DESIGN.md README.md run_strfind.bat demo/
├─ strfind/
│  ├─ __init__.py __main__.py cli.py
│  ├─ models.py textutil.py engine.py opener.py config.py
│  └─ ui/__init__.py ui/main_window.py ui/menu.py ui/theme.py
└─ tests/ test_textutil.py test_engine.py test_opener.py
          test_config.py test_cli.py test_ui_smoke.py fixtures.py
```

---

## 3. 数据模型

```python
@dataclass(frozen=True)
class SearchOptions:
    root: str                     # R1 搜索目录
    query: str                    # R2 字符串/正则
    case_sensitive: bool = False
    whole_word: bool = False
    use_regex: bool = False
    context_before: int = 10      # R3
    context_after: int = 10       # R3
    include_globs: tuple = ()     # ("*.py", "*.md")
    exclude_globs: tuple = ()     # ("*.min.js",)
    exclude_dirs: tuple = DEFAULT_EXCLUDE_DIRS  # .git node_modules __pycache__ ...
    max_file_mb: float = 10.0
    recursive: bool = True
    skip_binary: bool = True
    encoding: str | None = None   # None = 自动
    max_files: int = 0            # 0 = 不限
    workers: int = 0              # 0 = 自动

@dataclass(frozen=True)
class LineHit:
    line_no: int                  # 1-based
    count: int                    # 本行出现次数 (R4)
    spans: tuple[tuple[int,int], ...]   # 行内字符区间，供高亮
    excerpt: str                  # 截断到 500 字符的行摘要

@dataclass(frozen=True)
class FileHit:
    path: str
    encoding: str
    occurrences: int              # R4 该文件出现总次数
    hits: tuple[LineHit, ...]
    @property hit_lines -> int

@dataclass
class SearchStats:
    files_scanned / files_matched / occurrences / matched_lines
    bytes_read / elapsed_s / errors: list[tuple[path,str]]
    cancelled: bool / limit_reached: bool
```

**关键取舍：扫描阶段不保存上下文行。** 扫描只记录 `行号 + 次数 + 跨度`（每文件几 KB），预览时再按 `read_window(path, line_no, 10, 10)` 懒读取窗口（LRU 缓存最近 8 个文件的解码结果）。理由：一个目录可能有数万个命中行，全量保存上下文字符串会让内存膨胀 20–50 倍；而用户一次只看一个匹配点，懒读取既省内存又允许"上下文行数"运行时调节后立刻重算，无需重新扫描。

---

## 4. 匹配算法

```
compile_query(opts):
    body = opts.query if opts.use_regex else re.escape(opts.query)
    if opts.whole_word:
        body = r"(?<!\w)(?:" + body + r")(?!\w)"   # 用 lookaround 而非 \b，
                                                   # 因为 \b 对 "-foo-" / 中文边界不可靠
    flags = 0 if case_sensitive else re.IGNORECASE
    return re.compile(body, flags)
```

单文件流程（`search_file`）：

1. `os.stat` 判体积 > `max_file_mb` → 跳过（原因记入 errors 的 skipped 计数）。
2. 读前 4 KB：`is_binary()` 命中（含 `\x00` 或 >30% 不可打印控制字符）→ 跳过。
3. `decode_bytes()`：BOM 判定 → UTF-8 严格 → GB18030 严格 → cp1252 严格 → UTF-8 `replace` 兜底（记 `encoding="utf-8(replace)"` 便于排查）。
4. `text.splitlines()` 逐行 `finditer`，累计 `occurrences`，命中行生成 `LineHit`。
5. 有命中才返回 `FileHit`。

正则非法时 `SearchError` 上抛，UI 红字提示，不崩进程。

## 5. 上下文预览（R3）

`read_window(path, center_line, before, after) -> Window(lines=[(no, text)], encoding, first_line, last_line, total_lines, truncated)`

- 命中行号 1-based；窗口自动裁剪到 `[1, total_lines]`，所以文件开头/结尾的匹配不会出现空行或越界。
- 长行截断到 2000 字符并标注 `…[行已截断]`，避免一行几 MB 拖垮 Text 控件。
- 渲染：行号槽右对齐 + 内容；命中行 `background=#3a2f1a`，匹配子串 `+黄底加粗` 标签，非命中行灰色弱化；上下文分隔处插入 `⋯ 省略 N 行` 提示。
- 双击匹配行 → 记录"当前匹配点"，右键"打开并定位到行"把 `line_no` 传给编辑器。

## 6. 右键"打开方式"（R5）

```
右键命中文件（文件行 / 预览区均可）
├─ ▸ 打开方式
│    ├─ 📝 记事本          Notepad
│    ├─ ▸ Visual Studio Code      ← 自动发现
│    ├─ ▸ Notepad++               ← 自动发现
│    ├─ ▸ Sublime Text / IDEA …   ← 自动发现
│    ├─ ▸ 用户自定义应用…          ← 浏览 exe，持久化到 config
│    ├─ ─────
│    ├─ ▸ 更多已注册应用 (N)       ← HKLM/HKCU App Paths 枚举
│    └─ ▸ 选择其他应用…            ← rundll32 shell32.dll,OpenAs_RunDLL <path>
├─ 用默认程序打开                 ← os.startfile
├─ 打开并定位到第 N 行
├─ ─────
├─ 复制文件路径 / 复制该行文本 / 复制本文件全部匹配
└─ 在资源管理器中显示             ← explorer /select,"path"
```

应用发现 `resolve_app(spec)` 三级解析：`shutil.which(exe)` → 注册表 `…\CurrentVersion\App Paths\<exe>`（HKCU 优先，HKLM 其次）→ 常见安装目录 glob（`Program Files`、`%LOCALAPPDATA%\Programs`）。全部候选在启动后台线程解析，菜单里"未安装"的直接隐藏，避免用户点了报错。

命令模板化，便于测试且天然支持定位到行：

```python
AppSpec(name="Notepad++", exe="notepad++.exe",
        args='"{file}"',
        line_args='-n{line} -a "{file}"')     # code: -g "{file}:{line}"  idea: --line {line} "{file}"
build_command(spec, path, line) -> [exe, ...]  # line 为 None 或应用不支持时用 args
```

`subprocess.Popen(cmd, cwd=dirname, creationflags=DETACHED)`，启动失败（注册表路径失效等）捕获后回退 `os.startfile` 并在状态栏提示。

## 7. 并发与交互

- `threading.Thread` 主 worker：`os.walk` 产文件 → `ThreadPoolExecutor(max_workers=min(8, cpu*2))` 提交 → `as_completed` 收 `FileHit`。
- 结果与进度写入 `queue.Queue`；UI 用 `root.after(60ms)` 批量消费（每批最多 400 条 + `try: while ...: get_nowait()`），避免高频 `insert` 卡死 Tk。
- 取消：`threading.Event`；walk 循环与任务入口各查一次；已提交任务允许快速空转退出。
- 排序：文件列表按"匹配数降序 → 路径"预排序缓冲（结果多时先缓冲 800 条再排序刷新，之后增量追加）。

## 8. CLI（自动化验证入口）

```
python -m strfind --cli --root DIR --query STR [--regex|--word|--case]
                  [--include '*.py,*.md'] [--exclude ...] [--context 10]
                  [--json] [--max-hits 20] [--quiet]
```
`--json` 输出 `{stats, files:[{path,occurrences,hit_lines,hits:[{line,count,text,window:[…]}]}]}`，
使 R2/R3/R4 可被机器断言（`tests/test_cli.py` 就是这么验的）。

## 9. 测试策略

| 层次 | 用例要点 | 是否需 GUI |
|---|---|---|
| `test_textutil` | BOM/UTF-8/GB18030/cp1252 解码顺序、二进制判定、`read_window` 头部/尾部/越界/长行截断 | 否 |
| `test_engine` | 字面量/忽略大小写/全词/正则、出现次数 vs 命中行数、include/exclude、目录排除、非递归、体积上限、取消、非法正则、errors 记录 | 否 |
| `test_opener` | `build_command` 行号模板/引号转义、候选解析（monkeypatch `which`+注册表桩）、`openas`/`reveal` 命令构造、`detect_apps` 过滤未安装 | 否 |
| `test_config` | 保存/读取往返、损坏文件容错、原子写 | 否 |
| `test_cli` | 子进程跑真实样本目录，断言 json 的计数与 ±10 行窗口 | 否 |
| `test_ui_smoke` | 真实 Tk（`withdraw`）装配；注入结果后断言文件列表计数、预览文本含上下文与高亮区间、右键菜单含"打开方式"子菜单项；无显示环境自动 skip | 是 |
| 手工验收 | 在真实代码目录搜索、中文 GBK 文件、右键唤起应用、大目录取消 | 是 |

样本目录由 `tests/fixtures.py` 在临时目录生成（含 UTF-8 / GB18030 / UTF-16 / 二进制 / 超大 / 深层嵌套 / `.git` 噪声 / 中文长行），保证测试自包含、可重复。

## 10. 边界情况清单

| 场景 | 处理 |
|---|---|
| 目录不存在 / 无权限 | 状态栏红字，不抛异常；`os.walk(onerror=)` 收集错误 |
| 符号链接目录 | 默认 `followlinks=False`，避免环 |
| 空搜索词 | 直接提示"请输入搜索内容"，不扫描 |
| 正则为空/非法 | 编译期异常 → 状态栏提示 |
| 文件被占用（其他进程独占） | 捕获 `PermissionError` → errors 计数，继续扫描 |
| 一行 5 MB | 预览截断 2000 字符；`excerpt` 截断 500 字符 |
| 无命中 | 状态栏"扫描 N 个文件，0 命中"；列表清空 |
| 结果极多（10 万+） | `max_files` 上限 + `limit_reached` 标记；UI 仅按需渲染 |
| 文件在扫描后被删除 | 预览时捕获异常 → "文件已不存在，无法预览" |
| 中文路径 / 空格 / `&` | 全部用 `subprocess.Popen(list)` 参数列表，无 shell 注入面 |
| 应用菜单里 exe 已卸载 | 启动失败回退 `os.startfile` + 提示 |

## 11. 验收标准

1. `python -m strfind` 打开 GUI，选择目录 + 输入字符串 → 列表出现文件与匹配数，右侧显示 ±10 行且匹配处高亮。
2. 全部测试通过（`python -m unittest discover -s tests`）。
3. `python -m strfind --cli --json` 在样本目录上的计数与人工预期一致（自动化断言）。
4. 右键命中文件 → `打开方式` 列出本机已安装编辑器，点击真实打开该文件；"选择其他应用…"弹出系统对话框。
5. 十万级文件目录扫描时 UI 可交互、可取消。

---

## 12. 验收记录（实现完成后实测）

| 验收项 | 结果 | 证据 |
|---|---|---|
| 1. GUI 搜索 → 列表 + 数量 + ±10 行预览 + 高亮 | ✅ | `docs/screenshot.png`（真实窗口截图：3 文件 / 19 处，预览显示 48–68 行、第 58 行黄底高亮、`⋯ 上方省略 47 行`）；`test_ui_smoke.py` 断言同一行为 |
| 2. 全部测试通过 | ✅ 146→148 项 `OK` | `python -m unittest discover -s tests -t .` |
| 3. CLI JSON 与预期计数一致 | ✅ | `test_cli.py` 对 `EXPECT_TODO` 逐文件断言；手工运行见下 |
| 4. 右键 → 打开方式真实可用 | ✅（截图除外） | `test_menu.py` 结构断言；`test_ui_smoke.py` 直接内省真实 `tk.Menu` 条目（含"选择其他应用…"）；`test_integration_launch.py` **真启动**：中文带空格路径 + 行号参数透传 |
| 5. 大目录可交互、可取消 | ✅ | 实测工作区：**49 765 个文件 / 1555.4 MB / 48.80s**，跳过 7039 个（二进制/空/超大），47 条权限警告未中断；`test_cancel_stops_scan` 验证取消 |

实现过程中发现并修掉的真实缺陷（均由测试暴露）：

1. **UTF-16/UTF-32 文件被当成二进制**（NUL 是其 ASCII 字符的高位字节）→ 二进制探测改为 BOM 优先 + 无 BOM 的 UTF-16 形态识别。
2. `max_files` 在收尾阶段不生效 → 排空队列时同样判定上限。
3. `ttk.Spinbutton` 在 Tk 8.6 不存在 → 改 `tk.Spinbox`。
4. `tk.Menu.add()` 缺少 itemType 参数、`entrycget(i,"menu")` 返回名字字符串而非菜单对象 → 改 `add_command` / `add("separator")` + `nametowidget()`。
5. 参数模板先填路径再切词，导致**含空格/引号的路径被拆成多个参数** → 先把占位符屏蔽成记号、切词后回填。
6. 配置合并时 `"10"` 之类字符串能顶替数字 → 类型不符一律保留默认值。
7. 应用发现完成时把状态栏文案覆盖掉 → 改写入右侧提示区。
8. **（用户实测反馈）** 配置写 `%APPDATA%\StrFind` 被拒时，`PermissionError` 从 `Config.save()` 冒到 Tk 回调，表现为 `Exception in Tkinter callback` 长 traceback —— 实际影响只是"设置存不下来"。改为 `save()` 永不抛异常 + 候选位置回退链（`%APPDATA%` → `%LOCALAPPDATA%` → `~/.config` → 程序目录 `.strfind/` → 临时目录），`load()` 也会从上次实际落盘的位置读回；界面只在右下角提示一次。回归测试：`ConfigWriteFailureTest`（5 例）+ `test_unwritable_config_is_reported_not_raised`。
9. **（用户实测反馈）** `menu.add(separator=True)` 同样的误用还存在于 `_fill_recent_menu`（历史 ▾ / 文件→最近目录），点开菜单就崩。上一轮只修了右键菜单那份，因为冒烟测试只覆盖了 `ctx_menu`。新增 `test_every_menu_rebuilds_without_error`：遍历菜单栏及全部级联子菜单、执行每个 `postcommand`，并用"把代码改回带 bug 的版本"验证过该测试确实会失败（不是白测）。
10. 窗口销毁后 `_drain` 的 `after` 轮询仍在排队，Python 3.12 + Tk 8.6 下多次建/销毁解释器会触发 `Tcl_AsyncDelete: async handler deleted by the wrong thread` 直接干掉进程。现在 `_closing` 时轮询自行停止、`after` 重排也包了 `TclError`；测试侧改为**整个测试类共用一个 Tk 解释器**（顺带把 UI 测试从 16s 降到 5s）。副作用是暴露了原来被"每条用例新建窗口"掩盖的状态泄漏（上一条用例设了 `仅包含 *.py`），已在 `_reset_app` 里逐项复位。

### 一次自我造成的事故与恢复（值得记录）

修 bug 时用 PowerShell 的 `Get-Content -Raw` / `Set-Content` 改写 `main_window.py`，PowerShell 按 GBK 读取了 UTF-8 源码，写回后整个文件中文变乱码并语法崩掉。恢复与验证过程：

1. 先尝试逆变换（UTF-8 读 → GBK 编码 → UTF-8 解），因原损坏过程中已发生不可逆替换而失败；
2. 改用**用户机器上 Python 3.15 在损坏前编译出的 `.pyc`** 作为权威副本，用 `marshal` 导出全部 492 个字符串常量（含 131 条中文）与函数行号，据此逐字重建源码；
3. 验证一：重建后重新编译，与原 `.pyc` 的常量集合做对称差 —— **缺失 0 条、多出 0 条**，即所有字符串字面量与文档字符串逐字一致；
4. 验证二：159 项测试在 3.12 / 3.15 下全部通过；验证三：重新截图，界面中文全部正常；
5. 新增 `tests/test_source_encoding.py`（合法 UTF-8 / 无 U+FFFD / 能编译）作为长期闸门——这三条在本次事故当时都能立刻报警。

教训：**改源码只用 Python，不用 shell 的读写命令**；启发式检查（如"GBK 往返探针"）若会误伤正常中文就不该保留，宁可少一条会骗人的检查。

一处与设计的偏离：无人值守会话里 Tk 的弹出菜单不会映射（`winfo_ismapped()==0`），因此**没有**"打开方式"菜单的截图；菜单内容改由 `test_menu.py` + `test_ui_smoke.py`（内省真实 `tk.Menu`）断言，避免用示意图冒充真实效果。


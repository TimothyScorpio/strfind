# StrFind 原生版（C++ / Win32）—— 从零依赖角度重写 Python 版

Python 版是**功能参照实现**，本目录是它的**原生重写**：同样的界面、同样的搜索语义、同样的配置文件，
但产物是一个 **约 0.8 MB 的单个 exe**，不需要 Python，不需要 VC++ 运行时，不需要任何 DLL。

```
Python 版                原生版
─────────────────────    ─────────────────────────────
48 KB .pyw/.pyz          855,552 B（0.82 MB）StrFind.exe（免装 Python）
（需 Python 3.10+）       商店版同为 855,552 B；关于页纯文字，无收款码/打赏
PyInstaller 打包         ~12–18 MB（带 CPython + Tcl/Tk）
绿色目录包               ~25–60 MB
```

原生版含完整界面（列表 + RichEdit 高亮预览 + 自绘右键菜单 + 5 种界面语言），
所以比"只有引擎+CLI"的中间态（420 KB）大一些；导入表只有 9 个 Windows 自带 DLL：
`USER32 GDI32 SHELL32 ole32 COMDLG32 ADVAPI32 COMCTL32 SHLWAPI gdiplus + KERNEL32`。


---

## 1. 编译

需要 **VS2022 的 C++ 工作集**（`vcvars64.bat`）+ Windows 10/11 SDK。脚本会自动定位 VS。

```bat
powershell -ExecutionPolicy Bypass -File native\build.ps1
```

产出两个文件（同一套 .obj，两种子系统）：

| 产物 | 子系统 | 用途 |
|---|---|---|
| `native\dist\StrFind.exe` | `WINDOWS` | **双击开界面**，不闪黑框 |
| `native\dist\StrFindCli.exe` | `CONSOLE` | 给 `cmd` / PowerShell / CI 用：会等待进程结束、能重定向、能拿退出码 |

> 为什么是两个：`/SUBSYSTEM:WINDOWS` 的进程被 shell 启动时**不会等待**，`--cli` 的输出也就抓不到。
> 想 `StrFind.exe --cli ... > out.json` 请用 `StrFindCli.exe`。

关键编译/链接开关：

```
/O2 /MT                优化 + 静态 CRT（不依赖 vcruntime140.dll）
/utf-8                 源码与执行字符集都是 UTF-8
/GS /guard:cf          栈保护 + 控制流保护
/DYNAMICBASE /NXCOMPAT ASLR + DEP
/OPT:REF /OPT:ICF      删无用函数、合并相同函数（体积主要靠这两个）
/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup   双击无控制台，同时保留 --cli
不生成/不随包 PDB
```

只调用 Windows 自带 DLL：`kernel32 user32 gdi32 shell32 ole32 comdlg32 advapi32 comctl32
msimg32/gdiplus shlwapi msftedit`。**没有引入任何第三方库**（正则、编码识别、JSON 全是本仓库自研）。

### 1.1 微软商店版

同一个程序可以直接打成 MSIX 上架：

```bat
powershell -ExecutionPolicy Bypass -File native\build.ps1 -Store -Out dist-store\StrFind.exe
powershell -ExecutionPolicy Bypass -File store\build-store.ps1 -SkipBuild
```

`-Store` 定义 `SF_STORE_BUILD`，关于页会多一行"本版本通过 Microsoft Store 免费提供"的说明
（两种版本**都不含**收款码/打赏入口：关于页是纯文字），其余搜索、右键打开、CLI 和截图能力完全一致。

`src/strfind.rc` 给 exe 加了应用图标和 `VERSIONINFO`（`1.0.1.0`），
`src/sf_version.h` 是 CLI / 关于页 / 资源共用的版本号唯一来源。
商店包、图标、截图和上架资料的完整流程见 [`../store/README-STORE.md`](../store/README-STORE.md)。

### 1.2 界面语言（5 种，菜单里即时切换）

菜单 **帮助 → 语言** 提供 `简体中文 / English / 日本語 / 한국어 / 繁體中文`（单选勾选），
切换后所有控件、表头、菜单、提示、状态栏、预览页眉立即重排并重译，不需要重启。
选择写入配置 `"language"`（`zh-CN` / `en` / `ja` / `ko` / `zh-TW`），下次启动沿用；
`sf_config.cpp` 的默认值仍是 `zh-CN`，Python 参照版读写同一份 JSON 时不会丢这个键。

实现要点：

| 文件 | 作用 |
|---|---|
| `sf_i18n.h/.cpp` | `Language` 枚举、`tr()` 精确查表、`trf()` 的 `{0}` 模板、`nativeName()`；表里中文原文即键 |
| `sf_gui.cpp` | `layoutAll()` 用 `GetTextExtentPoint32W` 按译文重新量宽度（最小窗宽 960）；`retranslate()` 一次重设全部控件/表头/菜单 |
| `sf_gui_menu.cpp` | 内置应用名/备注保留中文原文，**显示时**才 `tr()`，切换语言无需重建缓存 |
| `sf_opener.cpp` | 启动失败等错误串在动作发生时取当前语言，不缓存 |

内置应用名（记事本、写字板、7-Zip 文件管理器）也是可译键；用户自定义应用名原样透传。

回归闸门：`native/tools/check-i18n.py` 扫描所有 `i18n::tr/trf/trw/trfw` 调用点，
要求每个字面量都能在表里找到、且五种语言都非空（当前 167 条、202 个调用点，`I18N CHECK OK`）。

## 2. 用法

命令行与 Python 版**完全同名同义**（含 `--dir`/`--str`/`-C` 等别名）：

```bat
StrFind.exe                                   :: 打开界面
StrFindCli.exe --cli --root D:\proj --query TODO
StrFindCli.exe --cli --root D:\proj --query "class\s+Foo" --regex --json
StrFindCli.exe --cli --root . --query TODO --include "*.py,*.md" --show-context
StrFindCli.exe --selfcheck                    :: 自检，见第 4 节
```

配置文件与 Python 版**互相可读**：同一个 `%APPDATA%\StrFind\config.json`
（候选位置回退链、`STRFIND_CONFIG` 覆盖、损坏自动备份成 `config.broken.<pid>.json` 都一致）。

## 3. 模块对照

| Python | 原生 | 说明 |
|---|---|---|
| `strfind/models.py` | `sf_models.h/.cpp` | SearchOptions / FileHit / SearchStats / parse_glob_list / make_excerpt |
| `strfind/textutil.py` | `sf_text.h/.cpp` | 二进制探测、BOM→UTF-8→GB18030→cp1252→replace 解码链、拆行、±N 行窗口、LRU |
| `strfind/engine.py` | `sf_engine.h/.cpp` | 目录遍历 + 线程池 + 单文件匹配 + 取消/上限/统计 |
| `strfind/cli.py` | `sf_cli.h/.cpp` | 文本输出与 `--json` 输出（逐字节对齐 Python） |
| `strfind/opener.py` | `sf_opener.h/.cpp` | 24 个内置应用模板、PATH/注册表/常见目录三级发现、无 shell 启动 |
| `strfind/config.py` | `sf_config.h/.cpp` | 配置读写 + 候选位置回退，**永不抛异常** |
| `strfind/ui/main_window.py` | `sf_gui.cpp` + `sf_gui_preview.cpp` + `sf_gui_menu.cpp` | Win32 原生界面（ListView + RichEdit 预览 + 自绘右键菜单） |
| `strfind/ui/menu.py` | `sf_gui_menu.cpp` | 右键菜单结构与动作分发 |
| `strfind/ui/theme.py` | `sf_gui_internal.h` 的 `color::` | 配色常量逐项照搬 |
| （Python 无对应） | `sf_i18n.h/.cpp` | 5 种界面语言的运行时切换（见 §1.2） |
| （Python `re` 模块） | `sf_regex.h/.cpp` | **自研正则引擎**，见 §5 |
| （`json` 标准库） | `sf_json.h/.cpp` | 与 `json.dumps(ensure_ascii=False, indent=2)` 逐字节一致 |

## 4. 验证（这是重写的重点，不是"看起来能跑"）

### 4.1 与 Python 版逐字段差分
`native/tests/diff_python.py` 用 Python 版自己的样本目录（`tests/fixtures.py`），让两个实现跑
**同一组参数**，然后深度比对 JSON：

```bat
python native\tests\diff_python.py --exe native\dist\StrFindCli.exe
```

覆盖 35 个场景：默认计数、区分大小写、全词三态、正则、非法正则、include/exclude、非递归、
体积上限、`--max-files`、二进制、GBK/UTF-16/UTF-8 混合编码、中文关键词、`--context 0/2`、
不对称上下文、`--top`、`--max-hits`、强制编码、单线程、`--exclude-dir`、`--no-ignore-config`、
错误退出码，以及文本模式的显示断言（含"不该出现的行确实没出现"）。

当前结果：**45 通过 / 0 失败**（其中 `--max-files` 只比 `limit_reached` 与文件数上限，
因为"命中上限时扫到第几个文件"本身取决于线程调度，两个实现各自每次也会波动）。

### 4.2 原生单元测试（不需要 Python）
`native/tests/test_main.cpp` 把 Python 侧 `test_textutil / test_engine / test_opener / test_config`
的断言搬成 C++ 断言，覆盖编码标签逐字、二进制判定、窗口边界（含 `center` 越界的既有怪癖）、
全词 4/5/6 三态、lookbehind、空匹配前进、引擎计数、配置容错与回退链、命令模板切词等。

```bat
powershell -ExecutionPolicy Bypass -File native\tests\build_tests.ps1
native\tests\test_main.exe
```

### 4.3 让产物自己证明能跑
```bat
StrFindCli.exe --selfcheck
StrFindCli.exe --selfcheck-json .selfcheck.json   :: 边跑边落盘，失败能看出卡在哪一项
```
跑两件事：引擎搜索（中文文件名 + GBK 中文内容）、界面能否创建。全通过退出码 0。

### 4.4 界面冒烟 + 截图取证
```bat
StrFindCli.exe --shot native\.shots\strfind-gui.png --root D:\你的项目 --query TODO
:: 指定选中的文件和匹配点，方便做一致性截图
StrFindCli.exe --shot shot.png --root D:\proj --query TODO --shot-file 1 --shot-hit 0
```
真建主窗口、真跑一次搜索、按真实通知链选中第一行，然后 `WM_PRINT` 把整棵窗口树同步画进
内存 DC（再由 GDI+ 编成 PNG），最后自己退出——不需要任何外部自动化工具去"启动 GUI 进程再截屏"
（那样在无桌面的受限会话里会因为子进程继承管道句柄而挂住）。输出形如：

```
界面自检：文件列表 69 行，匹配列表 74 行，子控件 34 个，截图 已保存 → …strfind-gui.png
shot-summary: file-rows=69 hit-rows=74 children=34 saved=1
  选中的匹配行 #0：264 | 1 | std::string withBom = bom16Le() + toUtf16LeBytes("UTF16 TODO...
```

> 历史故障：最早用 `PrintWindow(PW_RENDERFULLCONTENT)` 读 DWM 合成层，界面刚更新时偶尔截到上一帧，
> 列表/预览是空的。现在改用 `WM_PRINT`（同步 GDI），`store/make-screenshots.ps1` 还会用
> `shot-summary` 的 `file-rows` / `hit-rows` 校验，空结果最多重拍 3 次。

### 4.5 语言冒烟
```bat
StrFindCli.exe --lang-smoke
```
真建窗口，然后依次给窗口发 5 条语言菜单的 `WM_COMMAND`（和用户点菜单同一条代码路径），
逐项核对：窗口标题、帮助/语言菜单文字、查询标签、搜索按钮、分组框、预览提示、首列表头、
单选勾选位置，以及配置里写回的 `language`。最后回到简体中文，再走真实菜单命令打开**关于页**，
断言它是纯文字（标题 / 简介 / 隐私说明 / 关闭按钮齐全，**没有收款码、打赏或任何图片**）。
用临时配置文件，不碰用户的设置。
输出 `PASS`/`FAIL` 逐行，退出码 = 失败数，全过就是 `lang-smoke: 0 failed`。

### 4.6 实测结论（本机 2026-11-23）

| 验证 | 结果 |
|---|---|
| 与 Python 版 JSON 差分（44 场景 / 含错误码与文本模式） | **54 通过 / 0 失败** |
| 原生单元测试（48 用例 / 1023 断言，不需 Python） | **SUMMARY: 1023 passed / 0 failed** |
| `--selfcheck` | 退出码 **0**（GBK 中文检索 ✓ / 界面可创建 ✓；关于页纯文字，无收款码） |
| `--shot` 界面冒烟 | 退出码 **0**；13 个文件 / 21 处匹配 / 34 个子控件，连续 3 轮截图一致 |
| `--lang-smoke` | 退出码 **0**；5 种语言 + 关于页共 64 项断言全过 |
| `native/tools/check-i18n.py` | **I18N CHECK OK**（167 条译文 × 5，202 个调用点） |
| 导入表 | 9 个 Windows 自带 DLL，**无第三方依赖** |

重写过程中被这套验证抓出来并修掉的真实缺陷（都值得记住）：

1. 大小写折叠表在 worker 线程里并发初始化 → 堆损坏（0xC0000005），只在忽略大小写搜索时偶发。
2. CRT 的 `argv` 是 ANSI，中文 `--query 需要修复` 变乱码 → 改用 `CommandLineToArgvW`。
3. `--exclude-dir` 误把默认排除目录**替换**掉（应为追加）。
4. `--max-files` 在收尾阶段不生效（Python 是在最终 `as_completed` 循环里判定上限的）。
5. 正则：`(?<!\w)` 包装丢感叹号 → "正则+全词"必然编译失败。
6. 正则：`\1`–`\99` 数字下标算错，读到的是反斜杠。
7. 正则：lookaround 断言不是零宽（主程序 fall-through 进子程序）→ 不报错，只是命中数和 span 全错。
8. 正则：捕获组的"开始位置"被"结束位置"覆盖 → `(.)\1` 退化成每个字符都命中。
9. 界面：表头用 `LVITEMW` 发 `LVM_INSERTCOLUMNW`（应为 `LVCOLUMNW`）→ 表头文字是野指针，显示成方框。
10. 界面：第二行"搜索/停止"按钮坐标重叠，`搜索 (F5)` 被截断。

教训：**差分测试的用例必须覆盖"引擎存在的理由"本身**。前 4 个正则缺陷全都溜过了
当时 45 项断言——因为没有一个用例用到 lookaround / 反向引用 / "正则+全词"组合。
补上 9 个以 Python 为裁判的用例之后，这些才变成回归闸门。


## 5. 为什么自己写正则引擎

`std::regex` 用不了，三个硬理由：

1. ECMAScript 语法**不支持 lookbehind**，而"全词"正是 `(?<!\w)(?:…)(?!\\w)`
   （用 lookaround 而不是 `\b`：`\b` 对 `-foo-`、中英混排的边界判定不符合直觉）；
2. `\w \d \s` 要与 Python3 的 Unicode 语义一致（`str.isalnum()` 口径，中文算词字符）；
3. MSVC 的 `<regex>` 会往 exe 里塞进大量模板代码，跟"最小体积"目标相反。

所以 `sf_regex.cpp` 是 **解析 → AST → 字节码 → 显式回溯栈**的小引擎，覆盖
`.` `^` `$` `\A \Z \b \B`、字符类（范围/取反/`\d\w\s` 嵌套）、`()`/`(?:)`/`(?P<>)`、
`(?=) (?!) (?<=) (?<!)`、`* + ? {m} {m,} {m,n}` 及惰性、`|`、`\1..\99`、`\xHH \uHHHH \UHHHHHHHH`、
内联标志 `(?aiLmsux)` / `(?i:…)`；语义对齐 Python 的 `finditer`（非重叠、最左优先、空匹配前进 1）。

默认路径（字面量搜索 / 字面量+全词）**根本不进虚拟机**，走专门的码点子串匹配 + 边界判定，
这是绝大多数实际搜索的形态。

## 6. 与 Python 版的已知差异

诚实清单（都是有意为之或罕见边界）：

1. **忽略大小写用"简单小写"**，Python 的 `re.IGNORECASE` 是"完全折叠"：
   `ß ↔ ss`、`ſ ↔ s` 这类不折，ASCII、拉丁重音、希腊、西里尔、全角全部一致。
2. **`--exclude-dir` 与默认排除目录是"追加"**（和 Python 一致），但 C++ 里
   `SearchOptions.excludeDirs` 留空表示"用默认值"，测试要显式传非空列表。
3. **`--cli` 输出换行**：`--json` 写 LF（与 Python 一致）。配置文件写 **CRLF**——
   Python 侧 `Path.write_text` 在 Windows 上就是 CRLF，为了两边逐字节互通这里照搬。
4. GB18030 解码走系统代码页 54936 + 自写的字节结构校验；Python 的 codec 还会拒绝
   "结构合法但未分配码位"的四字节序列。实际中文文本无差别。
5. 大小写/空白判定用内置 Unicode 表（覆盖拉丁、希腊、西里尔、阿拉伯、中日韩、假名、Hangul
   与常用数字块），不随系统 locale 变化；极冷门文字（如某些古文字）可能判成"非词字符"。
6. `--selfcheck` 在**无桌面会话**（服务、部分远程桌面）里"界面可用性"一项会失败，
   但不影响退出码——CLI 仍然可用。
7. 右键"更多已注册应用"来自注册表 `App Paths`，本机装了什么就列什么，
   所以两台机器上的菜单内容不同（与 Python 版同样的行为）。
8. **界面语言切换只在原生版**：Python 参照版界面固定简体中文，只保证读写配置时保留 `language` 键。

## 7. 关于"防破解"

原生编译本身就把 Python 版最难防的一层（`.pyc` 可被反编译成接近源码的 Python）换成了
机器码：要还原逻辑得做反汇编，而不是 `uncompyle6`。此外本构建默认开了：

- 静态 CRT、无 PDB、不导出符号，`/OPT:REF /OPT:ICF` 后函数边界也更稀疏；
- `/GS`（栈 cookie）、`/guard:cf`（CFG）、`/DYNAMICBASE`（ASLR）、`/NXCOMPAT`（DEP）。

需要更强保护（加壳/虚拟化/反调试）请按需自行叠加——那属于发布策略，不是功能正确性的一部分，
我没有在这里塞反调试代码：它会触发杀软误报，也对认真逆向的人没用。

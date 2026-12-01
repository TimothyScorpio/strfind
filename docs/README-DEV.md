# StrFind —— 桌面字符串查找工具

指定目录 → 搜索字符串 → 看到**每个文件的匹配数量**与**匹配处上下 10 行预览** → **右键选择用哪个软件打开**命中文件（支持直接定位到行）。

纯 Python 3.10+ / Tkinter，**零第三方依赖**（截图用 Pillow 只是开发辅助）。平台 Windows 10/11，核心引擎跨平台。

![主界面](docs/screenshot.png)

---

## 1. 快速开始

```bat
:: 图形界面（双击即可）
run_strfind.bat

:: 等价命令
python -m strfind

:: 命令行模式（脚本 / CI 友好）
python -m strfind --cli --root D:\proj --query TODO
python -m strfind --cli --root D:\proj --query "class\s+Foo" --regex --json
python -m strfind --cli --root . --query TODO --include "*.py,*.md" --show-context
```

没有第三方库，Python 3.10+ 自带 tkinter 即可运行。

> `run_strfind.bat` 里**只能用 ASCII**。`cmd.exe` 按系统 OEM 代码页（中文系统是 GBK/936）解析批处理文件，
> 若把中文写进 .bat，UTF-8 字节会被当成命令执行，出现 `'鍒?python锛岃鍏堝畨瑁?Python' 不是内部或外部命令`
> 这类报错——程序界面仍是中文，只有启动脚本保持 ASCII。启动脚本会依次探测 `py -3` → `python`，
> 并检查 Python 版本 ≥ 3.10、是否有 tkinter、包能否导入，失败时给出可读提示。

## 2. 五项需求怎么落地

| 需求 | 界面位置 | 说明 |
|---|---|---|
| ① 指定目录 | 顶部 `目录` 输入框 + `浏览…` + `历史 ▾` | 也可粘贴路径；历史目录写入配置文件 |
| ② 搜索字符串 | `字符串` 输入框 + `区分大小写/全词/正则` + `仅包含/排除文件` | `Enter` 或 `搜索 (F5)` 开始，`停止` 可随时中断 |
| ③ 上下 10 行预览 | 右下 **上下文预览** | 默认 ±10 行，`上下 N 行预览` 可调 0–200；匹配子串黄底高亮，行号与编辑器一致，窗口外行数用 `⋯ 省略 N 行` 标注 |
| ④ 匹配数量 | 左列 **匹配数 / 命中行** | `匹配数`=出现次数，`命中行`=行数（同一行出现 3 次记 1 行 3 次）；状态栏给全局汇总；匹配列表还有每行 `次数` |
| ⑤ 右键选择软件打开 | 文件行 / 匹配行 / 预览区右键 → **打开方式 ▸** | 见下一节 |

操作动线：`搜索` → 左表出现文件与数量 → 点文件 → 右上列出每个匹配点 → 点匹配 → 右下显示 ±10 行 → 右键挑软件打开。

## 3. 右键"打开方式"（重点）

```
▸ 打开方式
    上次使用：Visual Studio Code        ← 记住你上次选的软件
    我的编辑器                          ← 你手动添加的软件，排在最前
    Visual Studio Code        定位到行   ← 标了"定位到行"的会带行号
    Notepad++ / Sublime Text / gVim / EmEditor / IDEA / PyCharm / Typora …
    记事本 / 写字板 / Chrome / Edge / Word / Excel / WPS …
    ▸ 更多已注册应用 (N)                ← 扫注册表 App Paths 得到的本机软件
    选择其他应用…（系统对话框）          ← 调 Windows 原生"打开方式"
    添加自定义应用…  /  移除自定义应用 ▸
用默认程序打开                    Enter
打开并定位到第 N 行               Ctrl+Enter
复制文件路径 / 复制文件名 / 复制第 N 行文本 / 复制本文件全部匹配结果
在资源管理器中显示                Ctrl+Alt+E     在此目录打开终端
```

* **自动发现**：`PATH` → 注册表 `App Paths`（HKCU/HKLM）→ 常见安装目录（`Program Files`、`%LOCALAPPDATA%\Programs`、Office 目录）。**没装的不显示**，避免点了报错。
* **定位到行**：不同软件参数不同，已内置模板 —— `code -g "文件:行"`、`notepad++ -n行 -a 文件`、`subl 文件:行`、`gvim -c 行 文件`、`emeditor /l:行`、`idea64 --line 行 文件`、`devenv /File 文件 /Line 行`。不支持定位行的（记事本）只打开文件。
* **安全**：所有启动都用参数列表、不走 shell；路径含空格、`&`、引号也不会被拆开（模板切词时路径不参与切词）。`.cmd` 启动器会自动包一层 `cmd.exe /d /c`。
* **失败回退**：目标程序起不来时自动退回系统默认程序，并在状态栏说明。
* **自定义应用**：`添加自定义应用…` 选任意 exe，持久化到配置；需要"定位到行"可自己写参数模板（高级用法，见 `DESIGN.md` 第 6 节）。

## 4. 搜索语义与细节

* **字面量**默认；勾选**正则**后按正则表达式解析，非法正则只在状态栏提示，不会崩。
* **全词**用 `(?<!\w)(?:…)(?!\w)` 而不是 `\b`：`-foo-`、中英混排下 `\b` 的边界判定不符合直觉。
* **编码**：BOM → UTF-8 → GB18030（含 GBK/GB2312）→ cp1252 → UTF-8 replace 兜底（编码列会标 `utf-8?` 便于排查乱码）。UTF-16/UTF-32 无论有无 BOM 都能正常搜索。
* **跳过**：二进制（NUL 探测，且能识别无 BOM 的 UTF-16）、空文件、超过 `max_file_mb`（默认 10 MB）的文件、噪声目录（`.git` `node_modules` `__pycache__` `dist` …）。
* **行号**：只按 `\n` / `\r\n` / `\r` 分行，不把 `\x0b`、`\u2028` 当行尾，保证与 VS Code / Notepad++ 行号一致。
* **大目录**：多线程扫描 + 流式出结果 + 可取消；实测 4.9 万文件 / 1.55 GB 全量扫描 48.8s，UI 全程可交互（见 §6）。
* **内存**：扫描阶段只记行号与次数，预览时按行号窗口懒读取（LRU 缓存 8 个文件），单文件逐行命中最多保存 5000 条（计数仍完整，列表会提示"匹配过多"）。

## 5. 配置

存：最近目录/搜索词、搜索选项与上下文行数、窗口大小、自定义应用、上次使用的应用、界面语言（`"language"`）。损坏会自动备份并回退默认值；可用环境变量 `STRFIND_CONFIG` 指定路径。

默认位置 `%APPDATA%\StrFind\config.json`，但**写不进去也不会影响使用** —— 会依次回退
`%LOCALAPPDATA%\StrFind` → `~/.config/strfind` → **程序目录旁的 `.strfind/`** → 系统临时目录，
哪个能写用哪个，并在界面右下角提示实际写入位置；全写不进也只是"设置不保存"，搜索照常进行。

> 之前这里直接写 `%APPDATA%`，在 AppData 被组策略设成只读 / OneDrive 重定向 / 受限沙箱的机器上，
> `PermissionError` 会冒到 Tk 回调里，表现为一大段 `Exception in Tkinter callback`。
> 现在 `Config.save()` 永不抛异常（回归测试：`test_config.ConfigWriteFailureTest`、
> `test_ui_smoke.test_unwritable_config_is_reported_not_raised`）。


## 6. 测试与验收

```bat
python -m unittest discover -s tests -t .        :: 160 项，Python 3.12 与 3.15 均通过
```

| 测试文件 | 覆盖 |
|---|---|
| `test_textutil.py` | 编码识别（含 UTF-16 无 BOM 不误判二进制）、行拆分与行号、±N 行窗口边界与长行截断 |
| `test_engine.py` | 字面量/大小写/全词/正则、出现次数 vs 命中行、过滤器、非递归、体积上限、取消、非法正则、不可读文件 |
| `test_opener.py` | 命令模板与引号/空格安全、应用发现三级解析、系统对话框与资源管理器命令、启动失败回退 |
| `test_menu.py` | 右键菜单结构（哪些应用可见、"定位到行"标注、行相关项出现条件） |
| `test_config.py` | 读写往返、损坏容错、类型校验、最近列表、自定义应用 |
| `test_cli.py` | 子进程跑 `--cli --json`，机器断言计数与 ±10 行窗口 |
| `test_ui_smoke.py` | 真实 Tk 窗口装配：列表计数、±10 行渲染、行坐标→行号映射、右键菜单条目、复制动作、选项持久化 |
| `test_integration_launch.py` | **真启动**：选中的应用真的被拿来打开该文件（中文带空格路径 + 行号透传） |
| `test_source_encoding.py` | 源码编码闸门：所有 `.py` 必须合法 UTF-8、不含 U+FFFD、能编译（防再犯"用 shell 改源码把中文写坏"） |

回归过的真实故障（都补了用例）：UTF-16 被误判二进制、`max_files` 不生效、`ttk.Spinbutton` 不存在、
`tk.Menu.add()` 误用（右键菜单与"历史/最近目录"两处，`test_every_menu_rebuilds_without_error` 会遍历菜单栏
与所有级联子菜单并执行其 `postcommand`）、含空格路径被拆成两个参数、配置写 `%APPDATA%` 失败冒到 Tk 回调、
窗口销毁后 `after` 轮询残留（Python 3.12 + Tk 8.6 表现为 `Tcl_AsyncDelete`）。

样本目录由 `tests/fixtures.py` 生成，每文件的期望计数都手工核对（`EXPECT_TODO` / `EXPECT_TODO_CS` / `EXPECT_QUERY`）。

实测：

```
扫描 49765 个文件 / 1555.4 MB / 48.80s，跳过 7039 个（二进制/空/超大），47 条权限警告未中断搜索
```

## 7. 已知限制

* "打开方式"的应用发现与系统对话框针对 Windows；核心引擎跨平台，但 Linux/macOS 下菜单里的系统"打开方式"会退化为默认程序。
* 只读搜索，不提供查找替换。
* 超长单行（>2000 字符）在预览里截断显示；行摘要截断到 240 字符。
* 无人值守/远程桌面环境下 Tk 弹出菜单可能不映射，因此本仓库截图只有主界面；菜单内容由单元测试与 GUI 冒烟测试直接断言。
* 本机的 `tempfile.mkdtemp()` 会按 `0o700` 建目录， resulting ACL 连本进程都无法再往里建/删子项。测试已改为 `os.makedirs` 建临时目录（见 `tests/__init__.py`）；调试期遗留的 `strfind/.test-tmp/`、`.acl-probe*/` 里少数空壳目录因此删不掉，已 `.gitignore`，不影响功能，可在能改权限的会话里清掉。

## 8. 目录结构

```
strfind/
├─ DESIGN.md            设计文档（需求映射、架构、数据模型、边界情况、验收记录）
├─ README.md            本文件
├─ run_strfind.bat      双击启动（纯 ASCII，规避 .bat 的代码页坑）
├─ docs/                运行截图：screenshot.png（主界面）
├─ strfind/             包：models textutil engine opener config cli + ui/(main_window menu theme)
├─ tests/               161 项测试 + fixtures.py 样本生成
└─ tools/               开发辅助：make_shots.py（截图）、make_single_file.py（单文件打包）
```

### 关于页面

「帮助 → 关于 StrFind」是自定义 Toplevel 窗口：版本号、功能简介、一行隐私说明（只读本地目录、
不联网、不上传），右下角关闭；`Esc` / `Enter` 也能关，重复点菜单只复用同一个窗口。

页面是**纯文字**：不含收款码/打赏入口，也没有任何图片控件，所以包内不需要 `assets/` 素材目录，
单文件打包也不用再把 PNG 转 base64 内联（`test_about_dialog_is_text_only` 盯住"不会把打赏加回来"）。

## 9. 单文件分发

```bat
python tools\make_single_file.py
```

产出**同一个程序的 48 KB 单文件**（`dist/StrFind.pyw` 与 `dist/StrFind.pyz` 内容完全相同，只是扩展名不同）：

| 产物 | 体积 | 用法 | 对方需要装 Python |
|---|---|---|---|
| `dist/StrFind.pyw` | **48 KB** | **双击**直接开界面 | 需要 Python 3.10+（`.pyw` 已关联 pythonw，不闪控制台） |
| `dist/StrFind.pyz` | **48 KB** | `py StrFind.pyz --cli --root . --query TODO` | 同上 |

原理是标准库 `zipapp`：把整个包压成一个 zip，根下放 `__main__.py`。`zipimport` 认的是文件里的
zip 签名、不看扩展名，所以换个 `.pyw` 后缀就能被 Windows 关联到 `pythonw.exe`。

### 已实测

* 用 Explorer 双击实际调用的那条命令（`C:\WINDOWS\pyw.exe "<文件>"`）跑通，退出码 0
* Python **3.12** 与 **3.15** 都通过 `--selfcheck`：引擎搜索、界面与关于对话框两项全 OK
* 程序没有图片素材（关于页纯文字），zipapp 直接打包整个包即可，无需 base64 内联这一步

### 为什么不用打包出"免装 Python"的 exe

对方没有 Python 的话，就必须把解释器一起塞进文件，体积下不去——这是 Tkinter 应用的地板，不是本项目的实现问题：

| 方式 | 体积量级 |
|---|---|
| zipapp 单文件（本项目） | **0.05 MB**（需 Python） |
| PyInstaller `--onefile` | 约 12–18 MB（Tk + tcl/tk 都要带上） |
| 绿色目录包（embeddable Python + 程序，zip 分发） | 约 25–60 MB |

真要走 exe，在有网络、且允许写入 Python 的 `site-packages` 的机器上一条命令即可：

```bat
pip install pyinstaller
pyinstaller --onefile --windowed --name StrFind -y -c strfind\app_entry.py
```

（本环境的 pip 装不了：PyInstaller 要写工作区外的 `site-packages`，被沙箱拦掉了。所以上面这条我**没有在这里实测过**，
不要当成已验证的产物；对开发者受众来说，48 KB 的 `.pyw` 才是合适的分发形态。）

> **补充（2026-11）**：上面"体积下不去"的结论只对"用 Python 打包"成立。
> 本仓库现在多了一份 **C++/Win32 原生重写**（目录 [`native/`](native/README.md)），
> 产物是 **约 0.8 MB 的单个 `StrFind.exe`**（绿色版与商店版均为 855,552 B）——免装 Python、不带 Tcl/Tk、不依赖 VC++ 运行时，
> 双击即用，导入表只有 9 个 Windows 自带 DLL。界面与搜索语义与本 Python 版对齐，
> 界面还支持**简体中文 / English / 日本語 / 한국어 / 繁體中文** 五种语言运行时切换，
> 并用 **44 场景 JSON 差分（54 项断言全过）+ 1023 条原生单元测试（0 失败）+ 5 语言与关于页冒烟** 证明一致。
> Python 版继续作为功能参照实现保留。


### 自检：别只看体积，要让产物自己证明能跑

```bat
py dist\StrFind.pyw --selfcheck
```

它会在这个可执行体里真跑一遍「引擎搜索（含中文名与中文编码）→ 界面与关于对话框（纯文字）」，
全通过退出码 0；`--selfcheck-json <路径>` 可边跑边落盘，失败时能看出卡在哪一项。
单文件/exe 最容易踩的"能启动但一用就崩"（zip 里读不到素材、打包漏 tkinter）都是靠它挡住的。

## 10. 微软商店版（MSIX）

`native/` 现在可以直接打成可提交 Microsoft Store 的 MSIX，详见 [`store/README-STORE.md`](store/README-STORE.md)。

```bat
:: 生成图标 / 商店图（需要 Pillow）
python store\make-assets.py

:: 构建未签名 MSIX（商店上传用；微软认证后自动签名）
powershell -ExecutionPolicy Bypass -File store\build-store.ps1

:: 本机验证：自签 + 安装（自签证书只用于测试，不上传）
powershell -ExecutionPolicy Bypass -File store\build-store.ps1 -SelfSign -Install
```

商店版和绿色版是**同一个原生程序**，差异只在打包与合规：

| 项目 | 绿色版 | 商店版 |
|---|---|---|
| 分发 | 单个 `StrFind.exe` | MSIX（x64），开始菜单 / 卸载 / 自动更新 |
| 打赏 / 收款码 | 无 | **无**（同一份代码；关于页是纯文字） |
| 命令行 | `StrFindCli.exe` | `strfind-cli.exe`（App Execution Alias） |
| 界面语言 | 帮助 → 语言（5 种即时切换） | 相同 |
| 图标 / 版本信息 | 无 | `native/src/strfind.rc`：图标 + `VERSIONINFO` |
| 截图 | 手工 | `--shot --shot-file N --shot-hit N`，可复现 |

`store/` 里还有上架需要的全部资料：4 张 1920×1080 截图、300×300 图标、1920×1080 hero、
中文商店文案（`listing/COPY.md`）、认证备注（`CERT-NOTES.md`）、
上架步骤（`SUBMISSION-CHECKLIST.md`）和可托管的隐私政策（`privacy/`）。

### 商店版构建注意

- `build-store.ps1` 默认用**测试身份**（`StrFind.Test` / `CN=StrFind Test`）。真正上传前必须换成
  Partner Center 的 `Identity Name` 和 `Publisher`，逐字符一致。
- MSIX 不需要你自己买证书：商店会在认证后签名；`-SelfSign` 只是为了本机安装测试。
- 界面支持 5 种语言（帮助 → 语言即时切换），默认简体中文；Store listing 仍按 `zh-Hans` 申报。
- 需要 `runFullTrust`（读取用户选择的任意目录、启动本机编辑器并传行号），认证备注里已写好理由。


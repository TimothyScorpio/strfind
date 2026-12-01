# StrFind 微软商店版

本目录把 `native/` 的 Win32 程序包装成可提交 Microsoft Store 的 MSIX，并附上商店上架需要的素材与文案。

## 快速开始

```powershell
# 1. 生成图标 / 商店图（需要 Pillow）
python store\make-assets.py

# 2. 构建未签名 MSIX（商店上传用；微软会在认证后自动签名）
powershell -ExecutionPolicy Bypass -File store\build-store.ps1

# 3. 本机验证：自签并安装（自签证书只用于测试，不要上传）
powershell -ExecutionPolicy Bypass -File store\build-store.ps1 -SelfSign -Install
```

产物：

| 文件 | 说明 |
|---|---|
| `store/out/StrFind_1.0.1.0_x64.msix` | **上传到 Partner Center 的未签名包** |
| `store/out/StrFind_1.0.1.0_x64_test.msix` | `-SelfSign` 生成的本机测试包 |
| `store/listing/AppTile_300x300.png` | 商店 1:1 图标 |
| `store/listing/Hero_1920x1080.png` | 商店 16:9 hero 图（无文字、无界面） |
| `store/listing/screenshots/*.png` | 1366×768 以上的真实界面截图 |
| `store/listing/COPY.md` | 可直接粘贴到 Partner Center 的文案 |
| `store/SUBMISSION-CHECKLIST.md` | 从注册账号到发布的步骤 |
| `store/CERT-NOTES.md` | 认证备注与 `runFullTrust` 理由 |
| `store/verify-package.ps1` | 不安装就能验证包：解包、manifest、资源、版本、selfcheck |

验证：

```powershell
powershell -ExecutionPolicy Bypass -File store\verify-package.ps1
```

## 真实上架前必须替换的值

`build-store.ps1` 默认用的是**测试身份**，直接上传会因身份不匹配被拒：

```text
-IdentityName         Partner Center → 产品 → View app identity details → Name
-Publisher           同一页面的 Publisher（形如 CN=Your Name, O=..., C=CN）
-DisplayName          你在商店预留的 App 名称
-PublisherDisplayName 发布者显示名
```

示例：

```powershell
powershell -ExecutionPolicy Bypass -File store\build-store.ps1 `
  -IdentityName "12345YourPublisher.StrFind" `
  -Publisher "CN=Your Name, O=Your Studio, C=CN" `
  -DisplayName "StrFind" `
  -PublisherDisplayName "Your Studio"
```

包名里的 Name 和 Publisher 必须逐字符一致（大小写、空格、逗号都算）。

## 商店版与原版的差异

| 项目 | 原版 | 商店版 |
|---|---|---|
| 打包 | 绿色 `StrFind.exe` | MSIX（x64），带开始菜单图标、卸载入口、App Execution Alias |
| 打赏 / 收款码 | 无（关于页纯文字） | 无（同一份代码、同一份关于页） |
| 命令行 | `StrFindCli.exe` | `strfind-cli.exe`（包内执行别名，装完即可在终端用） |
| 界面语言 | 帮助 → 语言，5 种即时切换 | 相同（菜单、控件、提示全部重译，写回配置 `language`） |
| 配置 | `%APPDATA%\StrFind\config.json` | MSIX 虚拟化到 `%LOCALAPPDATA%\Packages\<PFN>\LocalCache\Roaming\StrFind\config.json` |
| 图标 / 版本 | 无图标资源、无版本信息 | `strfind.rc`：应用图标 + `VERSIONINFO` |
| 截图 | 手工 | `--shot --shot-file N --shot-hit N` 可复现（`WM_PRINT` 同步渲染，无截空竞态） |

## 界面语言

商店版和绿色版是同一份代码：菜单 **帮助 → 语言** 可在
`简体中文 / English / 日本語 / 한국어 / 繁體中文` 之间即时切换（单选勾选），
选择写入配置 `"language"`，下次启动沿用。切换会重新量控件宽度、重设表头/菜单/状态栏，
不需要重启，也不会因为译文变长而重叠（最小窗宽 960）。

Store listing 的元数据语言仍按 `zh-Hans` 申报（包内 MRM 只做图标尺寸资源）；
应用内语言切换不依赖包语言，认证时也不需要额外的语言资源包。

## 无打赏 / 无外部支付

关于页是纯文字：只有版本、功能简介和一行隐私说明，**不含收款码、打赏入口或任何支付链接**。
微软商店政策 10.8.2 对应用内外支付渠道有严格要求，而本应用根本没有任何支付功能，
绿色版与商店版是同一份代码，所以不存在"商店版要额外编译掉二维码"的差异；
认证备注里也写明了这一点。

## 为什么用 MSIX 而不是直接传 exe

2026 年的 Store 也支持 MSI/EXE 直传，但要求安装包和其中所有 PE 都用**微软信任根 CA** 签名的代码签名证书；MSIX 则由商店免费签名。对这个 0.8 MB 的原生程序，MSIX 还能提供干净的安装/卸载、开始菜单入口和自动更新，维护成本更低。

## 本仓库里的验证结果（2026-11-23）

| 检查 | 结果 |
|---|---|
| `makeappx pack` | 成功，`StrFind_1.0.1.0_x64.msix` 约 1.28 MB（1,282,280 字节，SHA-256 `86F3AD65…0ED429`） |
| `store/verify-package.ps1` | 全部通过：manifest 无占位符、x64、`runFullTrust`、全部 logo、`resources.pri`、版本 1.0.1.0 |
| 解包后的 `StrFindCli.exe --version` | `StrFind 1.0.1` |
| 解包后的 `--selfcheck` | 退出码 0（引擎 / 界面两项通过） |
| `--lang-smoke`（5 种语言菜单切换 + 关于页） | **0 failed**：标题、菜单、控件、表头、单选勾选、配置写回，以及关于页"纯文字、无收款码/打赏"逐项通过 |
| `native/tools/check-i18n.py` | **I18N CHECK OK**（167 条译文 × 5 语言，202 个调用点） |
| 与 Python 版 JSON 差分 | **54 通过 / 0 失败** |
| 原生单元测试 | **1023 passed / 0 failed**（48 用例） |
| Python 单元测试 | **160 tests OK** |
| 本机安装测试 | **未完成**：当前受限会话不能写用户证书存储/AppX 部署（`Access denied`），不是包的问题。在普通管理员会话运行 `-SelfSign -Install` 即可验证 |

> WACK 已在 2026-11-23 运行，结果保留在 `store/wack/result-2026-11-23.xml`（`OVERALL_RESULT=WARNING`）。
> 已修复资源图片尺寸（`StoreLogo.png` 50×50、删除宽幅 targetsize 变体）和 high-DPI 感知
> （`SetProcessDpiAwarenessContext(PER_MONITOR_AWARE_V2)`）；重建包待重跑 WACK 确认。
> 剩余 optional “已阻止的可执行文件”警告的解释见 `CERT-NOTES.md` 第 4 节。

### 右键菜单与“打开方式”的两个修复（2026-11-24）

- **右键菜单弹两次**：List 控件会先发 `NM_RCLICK`、再转发 `WM_CONTEXTMENU`，两条路径各弹一次，
  第二次把第一次的选择吞掉。现在只由 `WM_CONTEXTMENU` 拥有弹窗，`NM_RCLICK` 只负责选中行。
- **“打开方式”启动不了应用**：原来对**所有**应用都用 `CreateProcessW(..., CREATE_NO_WINDOW)`。
  该标志只对控制台程序有意义，在 Windows 11 上会让记事本这类打包应用的 launcher 只起后台进程、
  不出窗口。现在：
  - 普通应用走 `ShellExecuteExW`（与资源管理器的双击、`cmd` 的 `start` 同一激活路径），
    并在启动后调用 `AllowSetForegroundWindow`，避免新窗口被压在后面；
  - 打包版记事本先尝试 `IApplicationActivationManager::ActivateApplication`
    （AUMID `Microsoft.WindowsNotepad_8wekyb3d8bbwe!App`），失败再回退 shell；
  - 只有我们自己为 `.cmd`/`.bat` 包的 `cmd.exe /d /c` 外壳才继续用 `CreateProcessW` 隐藏黑框。
  - 顺带修掉 Notepad++ 模板里并不存在的 `-a` 开关（它会被当成文件名，弹出“不存在，是否创建”）。

> 说明：`native\build.ps1` 产出的是绿色版 exe；商店包由 `store\build-store.ps1` 重新编译并打包。

### 1.0.1 的三个界面修复（2026-11-24）

- **命中列表第一列行号消失**：选中行是自绘的，`LVM_GETSUBITEMRECT` 对 `top=0` 返回的是**整行矩形**，
  于是行号被画到整行最右边、次数被画到最左边。现在第 0 列一律按列宽累加计算单元格。
- **预览高亮偏移几个字符、还会溢出到下一行**：RichEdit 会把 `\r\n` 归一成单个 `\r`，
  而片段下标是按 2 个字符算的，每过一个换行就偏移 1 个字符。现在预览文本统一用 `\n`
  分隔（RichEdit 归一后正好是 1 个字符），字符下标与控件内部位置严格对齐。
- **启动后点查询框没有光标**：`SetFocus` 原本在 `WM_CREATE` 里调用，此时顶层窗口还没激活，
  光标建不起来。现在改为 `ShowWindow` 之后投递 `WM_APP_FOCUS_QUERY` 再设焦点。
  截图自检新增一行 `焦点=query 光标=有` 作为回归探针。

> 版本号同步到 1.0.1：`sf_version.h`、Python `__version__`、`store/build-store.ps1`、
> `store/verify-package.ps1` 的默认值都已更新，`--version` 与 MSIX 清单均为 1.0.1 / 1.0.1.0。

## 已知限制（也写在商店描述里）

- 界面支持 5 种语言（简体中文 / English / 日本語 / 한국어 / 繁體中文），默认简体中文；商店 listing 文案仍为简体中文。
- 只读搜索，不做查找替换。
- 仅 Windows 10 2004+ / Windows 11，x64。
  - 本机 VS2022 没有装 ARM64 C++ 工具，所以只产出 x64 包；Windows 11 on ARM 通过 x64
    模拟运行。要原生 ARM64，在 VS Installer 勾选“MSVC v143 - ARM64 生成工具”，
    把 `build.ps1`/`build-store.ps1` 的架构参数扩展为 arm64，再打 `.msixbundle`。
- “打开方式”会启动你电脑上已安装的编辑器；商店版不捆绑任何第三方软件。
- 不联网、不收集遥测。

## 收费方案（规划）

见 [`MONETIZATION-PLAN.md`](MONETIZATION-PLAN.md)：**免费下载 + 一次性 Pro 内购**（¥68 / $9.99，首发 ¥48 / $6.99）。
这是 1.1 的规划，不是 1.0 的上架配置；当前 1.0 仍按免费上架，包和 listing 未因收费方案改动。

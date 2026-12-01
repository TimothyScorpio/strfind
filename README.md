# StrFind — 字符串搜索与字符串查找工具（Windows）

[![下载于 Microsoft Store](https://img.shields.io/badge/Microsoft%20Store-%E5%85%8D%E8%B4%B9%E4%B8%8B%E8%BD%BD-0078D4?logo=windows&logoColor=white)](https://apps.microsoft.com/detail/9N2XGVVGPPVW)
[![Windows](https://img.shields.io/badge/Windows-10%202004%2B%20%2F%2011-5C2D91?logo=windows95&logoColor=white)](https://apps.microsoft.com/detail/9N2XGVVGPPVW)
[![License: GPL v3](https://img.shields.io/badge/License-GPL%20v3-blue.svg)](LICENSE)

指定目录 → 输入字符串 → 立即看到**每个文件的匹配数量与命中行数**、每个匹配位置的**行号与行内容**，以及**匹配处上下 N 行预览**（命中高亮、行号与 VS Code 一致）；右键即可用 VS Code、Notepad++、Sublime Text、gVim、EmEditor、IDEA 等已安装的编辑器**打开命中文件并直接定位到第 N 行**。

纯本地运行：**不联网、无广告、无遥测**——搜索在你的电脑上完成，文件内容不会发往任何服务器。

**免费安装（Microsoft Store）：** <https://apps.microsoft.com/detail/9N2XGVVGPPVW>
（或在 Store 中搜索 “StrFind”；也可粘贴 `ms-windows-store://pdp/?ProductId=9N2XGVVGPPVW` 到浏览器地址栏直达）

![StrFind 主界面：字符串搜索结果、匹配位置与上下文预览](site/screenshots/01-results.png)

## 功能特性

- **字符串搜索 / 字符串查找**：按文件汇总匹配数量与命中行，一眼判断哪个文件最相关
- **上下文预览**：匹配处上下 N 行（默认 ±10，可调 0–200），匹配内容黄底高亮，行号与编辑器一致
- **右键“打开方式”**：自动发现本机编辑器，常用软件支持“定位到行”；可添加任意自定义程序
- **四种匹配方式**：字面量（默认）、正则表达式、全词、区分大小写
- **文件过滤**：仅包含 / 排除（支持通配符），自动跳过二进制与超大文件
- **编码识别**：UTF-8、UTF-16/32、GBK / GB2312 / GB18030 自动识别，中文内容搜索不乱码
- **性能**：多线程扫描、流式出结果、可随时停止；实测约 5 万文件 / 1.5 GB 全量扫描约 50 秒
- **多语言界面**：简体中文 / English / 日本語 / 한국어 / 繁體中文，菜单内即时切换
- **命令行模式**：`strfind-cli.exe --cli --root DIR --query STR [--regex] [--json]`，脚本与 CI 友好

## 适合谁用

- 在源码仓库里做**代码搜索**：找关键词、TODO、函数调用点，先看每个文件命中多少再决定读哪个
- 在文档 / 日志目录里做**文本查找**，按文件统计 + 上下文预览，不用逐个打开文件
- 想要一个绿色、离线、不联网的 **grep 前端**：支持正则表达式，还能直接读 GBK 老文件

## 安装

### Microsoft Store（推荐）

点击顶部徽章或上面的链接，免费安装，约 1.3 MB，无广告；更新随商店自动完成。

### 从源码运行（Python 版，零第三方依赖）

需要 Python 3.10+（tkinter 为标准库自带）：

```bat
python -m strfind
python -m strfind --cli --root D:\proj --query TODO --json
python -m strfind --cli --root . --query "class\s+Foo" --regex --include "*.py,*.md" --show-context
```

### 从源码构建（Win32 C++ / MSIX 商店版）

见 [native/README.md](native/README.md) 与 [store/README-STORE.md](store/README-STORE.md)（MSVC 构建脚本 + MSIX 打包 + Store 资产生成）。

## 隐私

只在你选择的目录中读取文件；应用不联网、不收集遥测、不要求登录；设置只保存在本机。完整说明见[隐私政策](site/privacy.html)。

## 许可证

代码以 **GPL-3.0** 许可发布 — 见 [LICENSE](LICENSE)：任何人可以自由使用、修改和再分发，但基于本项目的衍生版本必须同样以 GPL-3.0 开源。

"StrFind" 名称、标识与图标归 Timscorpio 所有，未经授权不得以该名称分发衍生版本或用于宣传。如需不受 GPL 约束的商业授权，请通过仓库 Issues 联系作者。

---

### English

**StrFind** is a lightweight, fully offline string search tool for Windows: search inside all files of a folder, see match counts per file, preview the context around every match, and open the hit with your favorite editor (VS Code, Notepad++, Sublime Text, gVim…) exactly at the matching line. Literal / regex / whole-word / case-sensitive matching; UTF-8, UTF-16 and GBK encodings handled automatically; free, no ads, no telemetry.

[Install free from the Microsoft Store](https://apps.microsoft.com/detail/9N2XGVVGPPVW).

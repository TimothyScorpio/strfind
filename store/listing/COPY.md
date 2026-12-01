# Microsoft Store 上架文案（简体中文，早期草稿）

> 已被 [`STORE-LISTING.md`](STORE-LISTING.md) 取代。最终可复制版本、5 种语言文案、
> 图片清单和验证命令都在 `STORE-LISTING.md` 与 `locales/` 中。本文件保留作历史参考。

下面内容可直接复制到 Partner Center 的 **Store listings → 中文（简体）** 页面。
`REPLACE_WITH_*` 是必须替换的占位符。

---

## Product name

```
StrFind
```

> 上架前先在 Partner Center「Check availability」。若 `StrFind` 已被占用，可改用
> `StrFind Studio`、`Haystack Finder` 等独特名称；不要用带版本号或纯描述性的标题。
>
> **不要用“字符串查找”作为产品名**：它是描述性词，Store 政策 10.1.1 要求标题独特且不能是
> 描述性文字/关键词堆砌。把“字符串查找”放到短描述和关键词里，产品名保持 `StrFind`。

## Short description（≤ 270 字符推荐）

```
在文件夹里快速搜索字符串：按文件汇总匹配数量，预览匹配处上下 N 行，右键就能用你常用的编辑器打开命中文件并定位到行。纯本地运行，免费、无广告、不联网。
```

## Description

```
StrFind 是一个轻量、纯本地的字符串搜索工具，适合在源码仓库、文档目录或任何文件夹里查找关键词。

输入目录和字符串，点击“搜索”，你会看到：

• 每个文件的匹配数量与命中行数，一眼看出哪里最相关；
• 右侧列出该文件的每个匹配位置（行号、次数、行内容）；
• 下方预览匹配处上下 N 行，匹配内容高亮显示，行号与编辑器一致。

找到之后，右键文件或匹配行 → “打开方式”，即可用 Visual Studio Code、Notepad++、Sublime Text、gVim、EmEditor、IDEA、PyCharm、Typora、记事本等已安装软件打开，并直接定位到第 N 行。也可以选择系统“打开方式”对话框，或添加任意自定义程序。

主要功能：
• 字面量、正则表达式、全词、区分大小写四种匹配方式
• 仅包含 / 排除文件（支持通配符），可跳过二进制与超大文件
• 自动识别 UTF-8、UTF-16、GBK/GB18030 等编码，中文搜索不乱码
• 多线程扫描，可在扫描过程中随时停止；结果实时出现
• 记住最近目录、搜索词、自定义编辑器和窗口大小
• 界面支持 5 种语言：简体中文 / English / 日本語 / 한국어 / 繁體中文，菜单「帮助 → 语言」即时切换
• 支持命令行：安装后可在终端运行 strfind-cli.exe --cli --root DIR --query STR --json

隐私：
StrFind 只在你选择的目录中读取文件，所有搜索都在本机完成。应用不联网、不收集遥测、不要求登录，也不会把文件名或文件内容发送到任何服务器。设置只保存在本机。

系统要求：
• Windows 10 版本 2004（build 19041）或更高，或 Windows 11
• x64 处理器
• 1 GB 内存
• 约 20 MB 磁盘空间
• 1024 × 768 或更高分辨率

说明：
• 界面默认简体中文，可在「帮助 → 语言」切换为 English、日本語、한국어、繁體中文。
• 只读搜索，不提供查找替换。
• “打开方式”需要你本机已安装对应的编辑器；应用不会捆绑或安装任何第三方软件。
```

## Product features（每项 ≤ 200 字符，最多 20 项，不要自己加项目符号）

```
按文件汇总匹配数量与命中行
上下 N 行上下文预览，匹配高亮
右键选择编辑器打开并定位到行
支持正则表达式、全词、大小写匹配
仅包含 / 排除文件，可跳过二进制
自动识别 UTF-8、UTF-16、GBK 编码
多线程扫描，可随时停止
界面 5 种语言，菜单内即时切换
纯本地运行，不联网、无广告
```

## Keywords（最多 7 个）

```
字符串搜索
文件搜索
代码搜索
文本查找
grep
正则表达式
开发工具
```

## Category

- 类别：**开发人员工具**
- 子类别：**开发人员实用工具**（如果列表里没有，选最接近的“实用工具”）

## Screenshots（按顺序上传）

| 文件 | Caption（中文） |
|---|---|
| `screenshots/01-search-results.png` | 按文件统计匹配数量，右侧预览匹配处上下文 |
| `screenshots/02-chinese-search.png` | 中文内容与 GBK/UTF-8 编码同样支持 |
| `screenshots/03-regex-search.png` | 正则表达式与全词匹配 |
| `screenshots/04-file-filters.png` | 用“仅包含”规则把搜索范围缩小到 Markdown 文件 |

> 文件均为 1920 × 1080 PNG，满足桌面截图 ≥ 1366 × 768 的要求。

## Store logos

| 文件 | 用途 |
|---|---|
| `AppTile_300x300.png` | 1:1 App tile icon（300 × 300） |
| `Hero_1920x1080.png` | Windows 10/11 和 Xbox 16:9 Super hero art（无文字、无界面） |

## Age rating（IARC 问卷）

- 暴力：无
- 性内容 / 裸露：无
- 脏话：无
- 酒精、烟草、毒品：无
- 赌博：无
- 用户生成内容：无
- 广告：无
- 应用内购买 / 订阅：**1.0 无；1.1 加 Pro 内购后改为“有”**
- 收集个人数据：**是（本地文件路径与偏好设置）** → 已在隐私政策中说明；不上传
- 预期评级：ESRB Everyone / PEGI 3 / USK 0 / CERO A

### “其他”页逐题答案

| IARC 问题 | 选择 | 理由 |
|---|---|---|
| 应用是否与其他用户共享用户的当前精确实际位置？ | **否** | 不访问位置 |
| 该应用是否允许用户购买数字商品？ | **1.0 否；1.1 是** | 1.0 免费、无内购；1.1 的 Pro 是数字商品 |
| 应用是否包含现金奖励、礼品卡、玩赚功能、可兑换的加密货币奖励或可转移的数字资产（例如 NFT）的发行？ | **否** | 无任何奖励/加密资产 |
| 该应用是网络浏览器或搜索引擎吗？ | **否** | 只搜索本机文件，不浏览网页、不做互联网搜索 |
| 应用是否主要是新闻或教育产品？ | **否** | 开发人员工具 |
| 此产品是否使用直接从分级委员会获得的分级，并且/或者将通过网络由物理介质在任何区域分发？ | **否** | 使用 Store/IARC 在线问卷；只做数字分发，无实体介质 |

## Properties

| 字段 | 值 |
|---|---|
| Privacy policy URL | `REPLACE_WITH_PRIVACY_URL`（必须公网可访问，见 `privacy/`） |
| Website | `REPLACE_WITH_WEBSITE`（可选） |
| Support contact | `REPLACE_WITH_SUPPORT_EMAIL`（公司账户必填） |
| System requirements | 见上方“系统要求” |
| Additional system requirements | 无需额外硬件 |

## Pricing and availability

- Base price：**免费**
- Markets：全部市场（或按需选择）
- Audience：Public
- Schedule：认证通过后尽快发布
- Free trial / sale / organizational licensing：不需要

## Submission options

- **Restricted capabilities**：`runFullTrust` 的正当理由见 `CERT-NOTES.md`，直接复制。
- **Notes for certification**：见 `CERT-NOTES.md`，直接复制。
- **Publishing hold**：默认（通过认证后发布）。

## 上架前必须替换的占位符

| 占位符 | 说明 |
|---|---|
| `REPLACE_WITH_PRIVACY_URL` | 把 `privacy/privacy-policy.html` 托管后的 URL |
| `REPLACE_WITH_SUPPORT_EMAIL` | 你的支持邮箱 |
| `REPLACE_WITH_WEBSITE` | 可选，产品主页 |
| `REPLACE_WITH_SUPPORT_URL` | 隐私政策或支持页面 URL |

## 认证备注里要写清楚的两点

1. 应用无需登录、无网络、无内购；测试步骤见 `CERT-NOTES.md`。
2. 应用不含收款码、打赏入口或任何支付链接；关于页只有版本、简介和隐私说明。

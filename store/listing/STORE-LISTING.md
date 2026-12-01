# StrFind �?Microsoft Store「Store listing」完整填写包

本文件是 Partner Center 上架�?**Store listings / Properties / Pricing / Age ratings / Submission options** 的填写索引。所有文案均已按 Partner Center 的字段上限校验，可直接复制�?
## 0. 先看结论

| 项目 | �?|
|---|---|
| Product name | **StrFind** |
| 类别 | **开发人员工�?*（Developer tools�?|
| 子类�?| **开发人员实用工�?*（Developer utilities；没有就选最接近的“实用工具”） |
| 版本 | **1.0.1.0**，x64，免�?|
| 1.0 内购 | **�?* |
| 商店语言 | 简体中文、English、日本語、한국어、繁體中�?|
| 应用内语言 | 同上 5 种，可在「帮�?�?语言」即时切�?|
| 隐私政策 | 必须�?**Yes** 并填 HTTPS URL |
| 截图 | 每种语言 4 张，1920 × 1080 PNG |
| App tile | 300 × 300 PNG |
| 16:9 Super hero art | 1920 × 1080 PNG，无文字、无界面 |
| 认证备注 | �?`../CERT-NOTES.md` |
| `runFullTrust` 理由�?00 字符框） | �?`../RESTRICTED-CAPABILITY-500.txt` |

> **产品名不要填“字符串查找�?*。它是描述性词，违�?Store 政策 10.1.1 对标题独特性的要求，也和包�?界面�?`StrFind` 不一致。把“字符串查找”放在短描述和关键词里�?
---

## 1. Store listings：按语言复制

每个语言页面的完整文案在 `locales/`�?
| 语言 | 文件 | 短描述字符数 | 描述字符�?|
|---|---|---|---|
| 简体中�?| [`locales/zh-CN.md`](locales/zh-CN.md) | 83 | 916 |
| English | [`locales/en-US.md`](locales/en-US.md) | 207 | 2,049 |
| 日本�?| [`locales/ja-JP.md`](locales/ja-JP.md) | 110 | 1,146 |
| 한국�?| [`locales/ko-KR.md`](locales/ko-KR.md) | 112 | 1,248 |
| 繁體中文 | [`locales/zh-TW.md`](locales/zh-TW.md) | 85 | 913 |

每个文件都包含以下可直接粘贴的区块：

1. **Product name** �?`StrFind`
2. **Short description** �?推荐 �?270 字符；字段上�?1,000
3. **Description** �?上限 10,000 字符
4. **Product features** �?9 条，每条 �?200 字符，字段最�?20 �?5. **Keywords** �?7 �?6. **Screenshot captions** �?4 条，每条 �?200 字符

### 其他 Store listing 字段

| 字段 | 填法 |
|---|---|
| **What's new in this version** | 1.0.1 各语言文案见 [RELEASE-NOTES-1.0.1.md](RELEASE-NOTES-1.0.1.md)；对应语言也在 `locales/<lang>.md` 末尾 |
| **Copyright and trademark info** | `© 2026 Timscorpio` |
| **Developed by** | `Timscorpio` |
| **Additional license terms** | 留空 |
| **Short title** | 可留空；如要填，`StrFind` |
| **Sort title** | 可留�?|
| **Voice title** | 可留�?|
| **Additional system requirements** | 留空（应用无额外硬件要求�?|
| **Trailers** | 不提供；1.0 不需要视�?|

> 描述里不要放 URL、HTML 或支付链接。支持邮箱、隐私政策、网站只填在 Properties 对应字段�?
---

## 2. 图片资源：精确尺寸和上传位置

全部文件都在 `store/listing/`�?
| 文件 | 尺寸 | Partner Center 位置 | 说明 |
|---|---|---|---|
| `AppTile_300x300.png` | 300 × 300 PNG | Store logos �?**1:1 App tile icon** | 强烈建议上传；上传后 Store 优先用它，而不是包内图�?|
| `Hero_1920x1080.png` | 1920 × 1080 PNG | Trailers and additional assets �?**Windows 10/11 and Xbox image (16:9 Super hero art)** | 无文字、无应用界面；不要放到底�?1/3 |
| `screenshots/zh-CN/01-results.png` �?4 �?| 1920 × 1080 PNG | Store listing �?简体中�?�?**Screenshots (Desktop)** | 见下�?|
| `screenshots/en-US/01-results.png` �?4 �?| 1920 × 1080 PNG | Store listing �?English �?**Screenshots (Desktop)** | 同上 |
| `screenshots/ja-JP/01-results.png` �?4 �?| 1920 × 1080 PNG | Store listing �?日本�?�?**Screenshots (Desktop)** | 同上 |
| `screenshots/ko-KR/01-results.png` �?4 �?| 1920 × 1080 PNG | Store listing �?한국�?�?**Screenshots (Desktop)** | 同上 |
| `screenshots/zh-TW/01-results.png` �?4 �?| 1920 × 1080 PNG | Store listing �?繁體中文 �?**Screenshots (Desktop)** | 同上 |

**每种语言上传 4 张，顺序固定�?*

| # | 文件 | 展示内容 |
|---|---|---|
| 1 | `01-results.png` | 搜索结果：按文件统计匹配�?+ 上下文预�?|
| 2 | `02-code-search.png` | 代码/中文内容搜索，实时结�?|
| 3 | `03-regex.png` | 勾选“正�?Regex/正規表現”后的正则匹�?|
| 4 | `04-file-filters.png` | “仅包含 `*.md`”后的文件过滤结�?|

**不需要上传：**

- 2:3 Poster art�?20 × 1080）——应用不是游戏，不需�?- 1:1 box art�?080 × 1080）——同�?- Xbox 图片——不发布�?Xbox
- 包内 `StoreLogo.png`�?0 × 50）——会自动从包中取；`AppTile_300x300.png` 优先

### 图片自检

```powershell
python store\listing\validate-listing.py
```

会检�?5 种语言的文案长度�? 张截图的 1920×1080 尺寸，以�?AppTile / Hero 尺寸�?
---

## 3. Properties

| 字段 | �?|
|---|---|
| Category | **Developer tools** |
| Subcategory | **Developer utilities**（如列表不同，选最接近的“Utilities”） |
| Secondary category | 可留�?|
| Privacy policy | **Yes** �?应用访问用户选择的本地文�?目录并保存最近记�?|
| Privacy policy URL | `REPLACE_WITH_PRIVACY_URL` �?必须是公�?HTTPS，见 `../privacy/README-HOSTING.md` |
| Website | `REPLACE_WITH_WEBSITE`（可选，有就填） |
| Support contact | `REPLACE_WITH_SUPPORT_EMAIL` �?公司账户必填 |
| Contact details | �?Partner Center 公司账户资料填写（公司名、地址、电话、邮箱） |
| System requirements | 见下�?|
| Additional system requirements | 留空 |

**System requirements（粘贴）�?*

```
Windows 10 version 2004 (build 19041) or later, or Windows 11
x64 processor
1 GB RAM
About 20 MB disk space
1024 × 768 or higher resolution
```

**Product declarations�?*

- `Windows can include this product's data in automatic backups to OneDrive` �?**取消勾�?*
- `This product allows users to make purchases, but does not use the Microsoft Store commerce system` �?**不勾�?*
- 其他声明保持默认

---

## 4. Age ratings（IARC�?
1.0 版本按以下答案填写：

| 问题 | 选择 |
|---|---|
| 是否与其他用户共享用户的当前精确实际位置�?| **�?* |
| 是否允许用户购买数字商品�?| **�?*�?.0 免费、无内购�?.1 �?Pro 后改“是”） |
| 是否包含现金奖励、礼品卡、玩赚功能、可兑换加密货币奖励或可转移数字资产（NFT）？ | **�?* |
| 是网络浏览器或搜索引擎吗�?| **�?*（只搜本机文件） |
| 是否主要是新闻或教育产品�?| **�?*（开发人员工具） |
| 是否使用直接从分级委员会获得的分级，�?或通过网络由物理介质分发？ | **�?* |
| 是否包含暴力、性内�?裸露、脏话、酒�?烟草/毒品、赌博？ | **�?* |
| 是否包含用户生成内容�?| **�?* |
| 是否包含广告�?| **�?* |
| 是否收集或共享个人数据？ | **�?*（本地文件路径与偏好设置；已在隐私政策说明，不上传） |

预期评级�?*ESRB Everyone / PEGI 3 / USK 0 / CERO A**�?
> 1.1 �?Pro 内购后，必须把“购买数字商品”改�?**�?*，并在描述中说明 Pro 是可选内购；1.0 不要提前写内购�?
---

## 5. Pricing and availability

| 字段 | �?|
|---|---|
| Base price | **Free** |
| Markets | 全部市场（或按需选择；建议先选主要市场） |
| Audience | **Public** |
| Discoverability | **Make this product available and discoverable in the Microsoft Store** |
| Schedule | **Release �?as soon as possible**；Stop acquisition �?**Never** |
| Free trial | 不提�?|
| Sale pricing | 不设�?|
| Organizational licensing | 可不启用 |

1.0 是免费应用；Pro 内购是后�?1.1 的事，本次提交不要添加任�?add-on�?
---

## 6. Submission options

| 字段 | 填法 |
|---|---|
| Publishing hold | 不设置（认证通过后发布） |
| Notes for certification | 复制 `../CERT-NOTES.md` �?1 �?|
| Restricted capabilities | 复制 `../RESTRICTED-CAPABILITY-500.txt`�?88 字符，适用�?500 字符上限）；必须声明 `runFullTrust` |
| Submission notification audience | 可留�?|

> `runFullTrust` 会触发人工审核。理由已经写好：读取用户选择的任意目录、启动用户选择的编辑器、发现已安装编辑器；应用不请求管理员权限、不联网、不装驱�?服务�?
---

## 7. 填写顺序（建议）

1. **Properties**：Category、隐私政�?Yes + URL、支持邮箱、System requirements�?2. **Pricing and availability**：Free、全部市场、Public、立即发布�?3. **Age ratings**：按�?4 节填完�?4. **Packages**：确认只�?`StrFind_1.0.1.0_x64.msix`，Windows 10/11 Desktop 已勾选�?5. **Store listings**：先填简体中文，再复制到其他 4 种语言；每种语言上传对应 `screenshots/<lang>/` �?4 张图�?6. **Submission options**：粘贴认证备注和 `runFullTrust` 理由�?7. �?**Submit for certification**�?
---

## 8. 上架前必须替换的占位�?
| 占位�?| 在哪�?| 说明 |
|---|---|---|
| `REPLACE_WITH_PRIVACY_URL` | Properties �?Privacy policy URL | 托管后的 HTTPS 地址 |
| `REPLACE_WITH_SUPPORT_EMAIL` | Properties �?Support contact | 能收信的支持邮箱 |
| `REPLACE_WITH_WEBSITE` | Properties �?Website | 可选；没有就留�?|
| `REPLACE_WITH_SUPPORT_URL` | 隐私政策 HTML | 支持页面/仓库地址，可�?|

隐私政策托管步骤�?`../privacy/README-HOSTING.md`�?
---

## 9. 版本 1.0 的边�?
- 免费、无广告、无内购、无打赏、无收款码�?- 不联网、不上传文件内容或路径、不收集遥测�?- 只读搜索，不提供查找替换�?- 界面 5 种语言，全部内置，不下载语言包�?- 商店截图已去除个人目录路径，使用中性的 `C:\StrFindDemo\shop-app`�?
## 10. 验证命令

```powershell
python store\listing\validate-listing.py
```

输出应包含：

```
zh-CN: short=83 desc=916 features=9 keywords=7 captions=4
en-US: short=207 desc=2049 features=9 keywords=7 captions=4
ja-JP: short=110 desc=1146 features=9 keywords=7 captions=4
ko-KR: short=112 desc=1248 features=9 keywords=7 captions=4
zh-TW: short=85 desc=913 features=9 keywords=7 captions=4
asset AppTile_300x300.png: 300x300
asset Hero_1920x1080.png: 1920x1080
OK
```

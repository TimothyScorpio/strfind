# StrFind 上架检查清�?
按顺序做，每完成一项打勾。所有路径都相对于仓库根目录 `strfind/`�?
## 0. 前置条件

- [ ] Windows 10/11 SDK（`makeappx.exe`、`makepri.exe`、`signtool.exe`�?- [ ] VS2022 C++ 工作集（`native/build.ps1` 需�?`vcvars64.bat`�?- [ ] Python 3 + Pillow（生成图标；`python store/make-assets.py`�?- [ ] Microsoft 账户，并�?[Partner Center](https://partner.microsoft.com/dashboard) 注册开发者账�?- [ ] 一个能公网访问的隐私政�?URL（见 `privacy/README-HOSTING.md`�?
## 1. �?Partner Center 创建产品

- [ ] Apps and games �?**New product** �?**MSIX or PWA app**
- [ ] 输入应用�?`StrFind` �?Check availability �?**Reserve product name**
  - 名称被占用时换一个独特名称（不要加版本号或纯描述词）
  - **不要填“字符串查找�?*：它是描述性词，违�?Store 政策 10.1.1；应放在短描�?关键词里
  - Store 产品名、包�?`DisplayName`、关于页/标题栏应统一�?`StrFind`
- [ ] 打开 **Product management �?View app identity details**，抄下：
  - `Identity Name`（例�?`12345YourPublisher.StrFind`�?  - `Publisher`（例�?`CN=Your Name, O=Your Studio, C=CN`�?  - `Package family name` 前缀不需要手填，构建脚本会用 Identity Name

> 这三个值和包内 `AppxManifest.xml` 必须逐字符一致；大小写、逗号、空格都算�?
## 2. 准备素材（已完成，可直接用）

- [x] 应用图标 `.ico`：`native/assets/strfind.ico`
- [x] MSIX 图标：`store/assets/*.png`
- [x] 商店 1:1 图标：`store/listing/AppTile_300x300.png`
- [x] 商店 16:9 hero：`store/listing/Hero_1920x1080.png`
- [x] 截图：`store/listing/screenshots/<lang>/01-results.png` �?`04-file-filters.png`�? 种语言 × 4 张，1920×1080�?- [x] 文案：`store/listing/STORE-LISTING.md` + `store/listing/locales/*.md`
- [x] 认证备注：`store/CERT-NOTES.md`

需要重新生成时�?
```powershell
python store\make-assets.py
python store\make-demo.py
# 截图使用中性根目录，避免商店图里出现个人用户目�?powershell -ExecutionPolicy Bypass -File store\make-screenshots-i18n.ps1 `
  -Root C:\StrFindDemo\shop-app
```

## 3. 构建真正的上架包

把第 1 步抄到的值填进去�?
```powershell
powershell -ExecutionPolicy Bypass -File store\build-store.ps1 `
  -IdentityName "12345YourPublisher.StrFind" `
  -Publisher "CN=Your Name, O=Your Studio, C=CN" `
  -DisplayName "StrFind" `
  -PublisherDisplayName "Your Studio" `
  -Description "在指定目录中搜索字符串，按文件汇总匹配数量，并预览匹配处上下 N 行�?
```

产物：`store/out/StrFind_1.0.1.0_x64.msix`

验证包结构（不需要证书）�?
```powershell
$sdk = "C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64"
& "$sdk\makeappx.exe" unpack /p store\out\StrFind_1.0.0.0_x64.msix /d store\out\unpacked /o
& .\strfind\native\dist-store\StrFindCli.exe --selfcheck
& .\strfind\native\dist-store\StrFindCli.exe --lang-smoke
```

- [ ] `makeappx` 打包成功、无 manifest 警告
- [ ] `StrFind.exe` / `StrFindCli.exe` �?`--version` 都是 `1.0.1`
- [ ] `--selfcheck` 退出码 0，且两项检查通过（引�?/ 界面�?- [ ] `--lang-smoke` 退出码 0（帮�?�?语言 5 种切换、标�?表头/单选勾�?配置写回全过�?
## 4. 可选：本机安装测试

> 商店包本�?*不需要签�?*；下面只用于本机验证。自签证书不能上传商店�?> 如果机器不允许写用户证书存储（例如受限沙箱），跳过这一步，用第 3 步的
> `makeappx` + `--selfcheck` 作为验证�?
```powershell
powershell -ExecutionPolicy Bypass -File store\build-store.ps1 -SkipBuild -SelfSign -Install
```

- [ ] `Get-AppxPackage -Name <IdentityName>` 能查到包
- [ ] 开始菜单能找到 StrFind，能启动、搜索、右键打开文件
- [ ] `strfind-cli.exe --version` 在终端可用（App Execution Alias�?- [ ] 卸载后开始菜单入口和 AppData 包数据被清理

## 4.5 WACK 复检�?026-11-23 结果后）

- [ ] 资源图片：`StoreLogo.png` �?50×50；没�?`Wide310x150Logo.targetsize-*`
- [ ] �?DPI：`SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)` 已生�?- [ ] 重跑 appcert：资�?DPI 两项 PASS；只�?optional “已阻止的可执行文件”警�?- [ ] 认证备注�?`CERT-NOTES.md` �?4 节解释该警告

## 5. 上传提交

- [ ] **Packages**：上�?`store/out/StrFind_1.0.1.0_x64.msix`
  - 设备家族：Windows 10/11 Desktop
  - 架构：x64（Windows 11 on ARM 通过 x64 模拟运行�?- [ ] **Properties**
  - Category：开发人员工�?�?开发人员实用工�?  - **Privacy policy**：�?**Yes**（Win32/`runFullTrust` 会读取用户选择的文�?目录，路径可能含个人信息；本机还保存最近目�?搜索词）
  - Privacy policy URL：第 0 步的 URL
  - **Product declarations**：取消勾�?“Windows can include this product's data in automatic backups to OneDrive�?  - **Product declarations**：不勾�?“This product allows users to make purchases, but does not use the Microsoft Store commerce system”（当前免费；未�?Pro �?Microsoft IAP 也不勾选）
  - Support contact：你的邮�?- [ ] **Age ratings**：完�?IARC 问卷（答案见 `listing/STORE-LISTING.md` �?4 节）
- [ ] **Store listings�? 种语言�?*
  - �?`store/listing/STORE-LISTING.md` �?`store/listing/locales/` �?Product name、Description、Short description、Features、Keywords
  - 每种语言上传对应 `screenshots/<lang>/` �?4 张截图（�?`01`→`04` 顺序�?  - 上传 `AppTile_300x300.png` �?`Hero_1920x1080.png`（图片只需传一次，各语言共用�?- [ ] **Submission options**
  - **Restricted capabilities**：粘�?[`RESTRICTED-CAPABILITY-500.txt`](RESTRICTED-CAPABILITY-500.txt)�?88 字符，适用�?500 字符上限；完整版�?`CERT-NOTES.md` �?2 段）
  - Notes for certification：粘�?`CERT-NOTES.md` �?1 段（+ 中文说明�?- [ ] **Pricing and availability**：免费，市场按需，Public
- [ ] Submit for certification

## 6. 认证期间可能被问到的问题（提前准备）

| 问题 | 回答 |
|---|---|
| 为什么声�?`runFullTrust`�?| �?`CERT-NOTES.md`：读取用户选择的任意目录、启动用户本机编辑器并传递文件路�?行号，AppContainer 无法实现 |
| 应用是否联网 / 收集数据�?| 否。隐私政策已说明只在本机读取用户选择的文件，设置只存本机 |
| 应用内是否有支付 / 打赏�?| 无。关于页是纯文字，不含收款码、打赏入口或任何支付链接 |
| 如何测试“打开方式”？ | 右键文件 �?打开方式 �?记事本；若本机没有内置模板，选“选择其他应用�?|
| 界面语言怎么切换�?| 菜单 **帮助 �?语言** 可在简体中�?/ English / 日本�?/ 한국�?/ 繁體中文 间即时切换，选择会写入配置并在下次启动沿用；不联网、不下载语言�?|
| UI 和商店文案有几种语言�?| 界面 5 种语言；Store listing 也提�?5 种语言（简体中文、English、日本語、한국어、繁體中文），每种语言使用对应 `screenshots/<lang>/` 截图 |

## 7. 发布后的更新

每次更新�?
1. �?`native/src/sf_version.h` 的版本号（例�?`1.0.1`）和 `build-store.ps1 -Version 1.0.1.0`
2. 重新跑第 3 �?3. 新建提交，上传新包；Store 会自动更新用户设�?4. �?Store listing �?“What's new in this version�?里写变更

版本号规则：四段式，前三段可改，第四段留 0（Store 保留）�?
## 8. 常见拒绝原因与对应处�?
| 拒绝原因 | 处理 |
|---|---|
| Identity/Publisher �?Partner Center 不一�?| �?`-IdentityName` / `-Publisher` 重新打包；逐字符核�?|
| 缺少隐私政策 URL | 托管 `privacy/privacy-policy.html`，填�?Properties |
| `runFullTrust` 未批�?| 提交时在 Restricted capabilities 写清楚理由（本仓库已提供�?|
| 截图小于 1366×768、含个人路径或额�?logo | �?`make-screenshots-i18n.ps1` 和中性根目录生成 1920×1080 图，不要加边�?营销�?|
| 应用内出现应用外支付 | 应用不含任何收款�?支付入口；关于页只有版本、简介和隐私说明 |
| 应用�?1366×768 下控件重�?| 已修复提示条遮挡第三行的问题；仍建议�?1024×768 �?1920×1080 各跑一�?`--shot` |
| 应用启动即崩�?| 先跑 `StrFindCli.exe --selfcheck`；再在干净用户配置下启�?|

# StrFind 隐私政策 / Privacy Policy

**生效日期：2026 年 11 月 23 日**

StrFind（“本应用”）是一个在 Windows 上本地运行的文件字符串搜索工具。本政策适用于当前免费版，以及未来通过 Microsoft Store 提供 Pro 内购的版本。

## 1. 我们不向服务器收集或传输的信息

本应用**不会把你的搜索词、文件名、文件内容或目录路径上传到任何服务器**。具体而言：

- 所有搜索都在你的设备上完成，没有把数据发送到开发者服务器的功能。
- 本应用没有遥测、崩溃上报、广告或分析 SDK。
- 本应用不会读取你的 Microsoft 账户、联系人、位置、摄像头、麦克风或剪贴板。
- 当前免费版不联网；未来 Pro 内购版仅通过 Microsoft Store 查询购买/许可证状态（见第 4 节）。

## 2. 本应用在本机访问的数据

为了完成搜索，本应用需要：

- **读取你选择的目录中的文件内容**，以统计匹配数量并生成上下文预览。这些内容只存在于本机内存中，关闭应用后释放。你选择的目录或文件路径可能包含个人信息（例如包含用户名的路径），但这些数据同样不会离开你的设备。
- **读取系统环境变量 `PATH`、注册表 `HKCU\Software\Microsoft\Windows\CurrentVersion\App Paths` 和 `HKLM\...\App Paths`，以及常见安装目录**，用来发现你已安装的编辑器，供“打开方式”使用。这只是读取，不修改注册表。
- **在你选择“打开方式”时，用你指定的编辑器的命令行参数启动它**，并传入文件路径（以及可选的行号）。

这些数据都不会离开你的设备。

## 3. 本机保存的设置

本应用把偏好设置保存在一个本地 JSON 文件里：

- 未打包版：`%APPDATA%\StrFind\config.json`（不可写时回退到 `%LOCALAPPDATA%`、`~/.config`、程序目录的 `.strfind\`、临时目录）。
- Microsoft Store 版：`%LOCALAPPDATA%\Packages\<包标识>\LocalCache\Roaming\StrFind\config.json`。

文件内容包括：最近使用的目录和搜索词、搜索选项、窗口大小、你手动添加的编辑器路径、上次使用的编辑器，以及 Pro 授权状态缓存。**这些内容只保存在本机**，不会上传。你可以在应用中清除历史记录，或直接删除该文件；卸载 Store 版时，Microsoft 会删除包数据。

## 4. 第三方与 Microsoft Store

本应用不集成任何第三方分析、广告或数据经纪服务。

如果你通过 Microsoft Store 购买 Pro：

- 购买、付款、退款和发票由 Microsoft 处理；本应用**不会接触或保存你的支付卡、银行账户或账单信息**。
- 应用会通过 Microsoft Store API 查询当前账户是否拥有 Pro 授权，以决定是否解锁功能；这一过程可能连接 Microsoft Store 服务。
- Microsoft 对商店购买和账户数据的处理适用 [Microsoft 隐私声明](https://privacy.microsoft.com/)；本政策只描述本应用自身的数据处理。

## 5. 儿童隐私

本应用不面向儿童设计，也不主动收集儿童的个人信息。由于所有搜索都在本机完成，本应用不会把儿童数据发送给开发者。

## 6. 数据删除与联系

要删除本机保存的数据，请删除第 3 节中的配置文件或卸载应用。如有隐私相关问题，请联系：

- 电子邮件：`REPLACE_WITH_SUPPORT_EMAIL`
- 支持页面：`REPLACE_WITH_SUPPORT_URL`

## 7. 政策更新

如果本应用未来加入新的联网功能或 Store 服务，我们会在上线前更新本政策，并在商店描述中说明。继续使用更新后的应用即表示你接受更新后的政策。

---

# StrFind Privacy Policy (English summary)

StrFind is a local-only Windows file search utility. All searches run on your device. It does not send your search terms, file names, file contents, or folder paths to any server. It has no telemetry, crash reporting, advertising, or analytics SDK. It reads the files in the folder you choose and stores your preferences, including recent folders/queries and Pro license status, in a local JSON file (`%APPDATA%\StrFind\config.json`, or the MSIX-virtualized `%LOCALAPPDATA%\Packages\...\LocalCache\Roaming\StrFind\config.json`). The folder paths you choose may contain personal information; they stay on your device. The current free version does not connect to the internet. A future Pro in-app purchase version will contact Microsoft Store only to query license entitlement; purchases, payments, and refunds are handled by Microsoft under the [Microsoft Privacy Statement](https://privacy.microsoft.com/). You can delete the local config file or uninstall the app to remove local data. Contact: `REPLACE_WITH_SUPPORT_EMAIL`.

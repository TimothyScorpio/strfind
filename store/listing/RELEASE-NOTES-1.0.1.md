# StrFind 1.0.1 更新内容（Store「What's new in this version」用）

> 相对版本：1.0.0 → 1.0.1
> 性质：仅缺陷修复，**没有新增功能、没有界面改版、没有价格/内购变化**。
> 用法：把下面「Partner Center 文案（中文）」整段粘进 Store 提交页的 *What's new in
> this version* 输入框即可；英文版供备用/英文市场使用。技术版仅供仓库内追溯，不要粘进商店。

---

## 1. Partner Center 文案（中文，推荐直接粘贴）

```
本次更新全部是问题修复，界面和用法与 1.0.0 一致。

· “打开方式”更可靠：修复了在某些应用上点了没反应的问题，记事本、Notepad++ 等现在能正常打开目标文件，并把窗口切到前台；此前个别情况下右键菜单会弹出两次，也已修复。
· 结果列表更准确：修复“匹配位置”里选中行的行号列被挤到最右侧、看起来像消失的问题。
· 预览更准确：修复上下文预览中命中行的高亮块向后偏移几个字符、并溢出到下一行开头的问题，现在高亮严格从行首到行尾。
· 输入更顺手：启动后光标会立即出现在“字符串”输入框，可以直接键入，不用先点一下别处再点回来。
· 修复“在此目录打开终端”时终端窗口不显示的问题。
· 版本号升级为 1.0.1。
```

字数约 330 字（含标点），远低于 Store 的 1,500 字符上限。

## 2. 一行版（放在更新摘要/通知里）

```
提升“打开方式”和预览的可靠性：修复部分应用无法打开、右键菜单重复弹出、命中行号列错位、预览高亮偏移、启动后光标不显示等问题。
```

## 3. Partner Center copy (English, optional)

```
This update contains bug fixes only; the UI and workflow are unchanged from 1.0.0.

- More reliable "Open with": fixed cases where the chosen app did not launch. Notepad and Notepad++ now open the selected file and bring their window to the front. Also fixed the right-click menu occasionally appearing twice.
- More accurate results: fixed the line-number column being squeezed to the far right (looking as if it disappeared) on the selected row of the match list.
- More accurate preview: fixed the highlighted hit line being shifted a few characters to the right and spilling into the next line. The highlight now spans exactly the whole line.
- Immediate typing: the caret now appears in the search box right after launch.
- Fixed "Open terminal here" opening an invisible console window.
- Version bumped to 1.0.1.
```

## 4. 完整更新日志（面向用户，仓库内使用）

| 类别 | 1.0.0 的表现 | 1.0.1 的表现 |
|---|---|---|
| 打开方式 | 对**所有**应用都用 `CreateProcessW(..., CREATE_NO_WINDOW)`。该标志只对控制台程序有意义，Windows 11 上会让打包应用（记事本等）的启动器只起后台进程、不出窗口；Notepad++ 还会被塞进一个不存在的 `-a` 参数，弹出“文件不存在，是否创建？” | 普通应用改走 `ShellExecuteEx`（与资源管理器双击、`cmd start` 同一激活路径），启动后调用 `AllowSetForegroundWindow` 争取前台；打包版记事本先走 `IApplicationActivationManager`；Notepad++ 模板去掉 `-a`；应用路径一律解析成绝对路径 |
| 右键菜单 | 列表控件先发 `NM_RCLICK`、再转发 `WM_CONTEXTMENU`，两条路径各弹一次菜单，第二次把第一次的选择吞掉 | 只由 `WM_CONTEXTMENU` 拥有弹窗，`NM_RCLICK` 只负责选中行 |
| 命中列表行号 | 选中行自绘时，`LVM_GETSUBITEMRECT` 对 `top=0` 返回**整行矩形**，行号被右对齐画到整行最右边，看上去“行号消失” | 第 0 列一律按列宽累加计算单元格，三列各就各位 |
| 预览高亮 | RichEdit 会把 `\r\n` 归一成单个 `\r`，而片段下标按 2 个字符算，每过一个换行偏移 1 个字符；预览里十几行后偏移十几字符，高亮尾部溢出到下一行 | 预览文本统一用 `\n` 分隔，字符下标与控件内部位置严格对齐，高亮严格从行首到行尾 |
| 启动光标 | `SetFocus` 在 `WM_CREATE` 里调用，顶层窗口尚未激活，光标没建立，点查询框看不到光标 | `ShowWindow` 之后投递 `WM_APP_FOCUS_QUERY` 再设焦点，启动即可直接键入 |
| 终端 | `CREATE_NO_WINDOW` 造出一个**没有窗口**的控制台，“在此目录打开终端”看不到终端 | 终端启动不再隐藏窗口 |
| 版本 | `1.0.0` / `1.0.0.0` | `1.0.1` / `1.0.1.0`（exe `VERSIONINFO`、MSIX 清单、Python `__version__`、构包脚本默认值同步） |

## 5. 提交时注意

- **不要**在更新说明里提“新增功能”“界面改版”“性能提升 X%”之类——1.0.1 没有这些。
- 包版本变了，**WACK 需要重跑**（见 `../CERT-NOTES.md` 第 4 节：预期只剩 optional「已阻止的可执行文件」警告）。
- 商店包文件名：`store/out/StrFind_1.0.1.0_x64.msix`（1,282,280 字节，SHA-256 `86F3AD65BE3344D7A542C7601B83024BB6419AB41511A57E33482D22720ED429`）。
- 若之后要提交 1.0.2，把本节内容另存为新文件，不要覆盖历史发布说明。

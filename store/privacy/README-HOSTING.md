# 托管隐私政策（商店必填）

微软商店要求 Win32/Desktop Bridge 产品提供**公网可访问**的隐私政策 URL。
`privacy-policy.html` 已经写好，只需要托管并替换两个占位符。

## 1. 替换占位符

在 `privacy-policy.html` 中搜索并替换：

| 占位符 | 替换为 |
|---|---|
| `REPLACE_WITH_SUPPORT_EMAIL` | 你的支持邮箱（例如 `strfind.support@yourdomain.com`） |
| `REPLACE_WITH_SUPPORT_URL` | 支持页面/仓库地址（可选，但建议填） |

> 不要用示例邮箱；认证员和用户都会看到它。

## 2. 选择托管方式

### 方案 A：GitHub Pages（免费、最省事）

1. 新建一个仓库（可以是私有仓库，Pages 仍可公开）。
2. 把 `privacy-policy.html` 放到仓库根目录，重命名为 `index.html`。
3. Settings → Pages → Source: `Deploy from a branch` → `main` / `/ (root)` → Save。
4. 等 1–2 分钟，访问 `https://<用户名>.github.io/<仓库名>/`。
5. 这就是填到 Partner Center 的 **Privacy policy URL**。

### 方案 B：Cloudflare Pages / Netlify / Vercel

- 直接把 `privacy-policy.html` 作为静态站点上传，得到 `https://...` 域名。
- 这些平台都支持自定义域名。

### 方案 C：已有网站

- 上传到 `https://yourdomain.com/strfind/privacy.html`。
- 确认无需登录、没有地区限制、HTTPS 有效。

## 3. 自检

- [ ] 用浏览器无痕模式打开 URL，能直接看到政策正文，不需要登录
- [ ] URL 是 `https://`，证书有效
- [ ] 页面里没有 `REPLACE_WITH_` 字样
- [ ] 邮箱可收信
- [ ] 把同一个 URL 填到 Partner Center → Properties → Privacy policy URL

## 4. Partner Center 填表选择

| 字段 | 选择 |
|---|---|
| Properties → Privacy policy: “Does your app access, collect, or transmit personal information?” | **Yes** |
| Privacy policy URL | 托管后的 HTTPS URL |
| Product declarations → “Windows can include this product's data in automatic backups to OneDrive” | **取消勾选**（避免最近目录/搜索词被备份到 OneDrive） |
| Product declarations → “This product allows users to make purchases, but does not use the Microsoft Store commerce system” | 当前免费版**不勾选**；未来 Pro 用 Microsoft IAP 也**不勾选** |

> 为什么选 Yes：StrFind 是 Win32/`runFullTrust` 应用，会读取用户选择的文件/目录，路径可能包含个人信息；同时本机保存最近目录、搜索词等设置。即使不上传，也属于“访问个人信息”。商店政策 10.5 明确 Desktop Bridge/Win32 产品通常必须有隐私政策；选 No 也可能被商店按 capability 自动改成 Yes，导致前后不一致。

## 5. 更新政策

修改 HTML 后重新部署，并在页面顶部更新“生效日期”。政策内容变化较大时，建议同时在
Store listing 的 “What's new in this version” 里说明。

# Store listing — English (United States) (en-US)

## Product name

```
StrFind
```

## Short description

```
Search strings across folders and see match counts per file, context previews, and open hits at the line in your favorite editor. Regex, whole word, case, and file filters included. Local-only, free, no ads.
```

## Description

```
StrFind is a lightweight, local-only string search tool for source trees, documentation folders, and any directory where you need to find text fast.

Choose a folder and enter a search string. StrFind shows:

• Match counts and hit lines per file, so you can see where the relevant results are;
• Every match in the right-hand list, with line number, count, and line content;
• A context preview with N lines above and below each hit, highlighting the match and keeping line numbers aligned with your editor.

Right-click a file or match and choose Open with to launch it in an installed editor such as Visual Studio Code, Notepad++, Sublime Text, gVim, EmEditor, IntelliJ IDEA, PyCharm, Typora, or Notepad, and jump straight to the matching line. You can also use the system Open with dialog or add any custom program.

Key features:

• Literal, regex, whole-word, and case-sensitive matching
• Include/exclude file filters with wildcards; skip binary and oversized files
• Automatic UTF-8, UTF-16, and GBK/GB18030 detection, so CJK text stays readable
• Multithreaded scanning with live results and a stop button
• Remembers recent folders, queries, custom editors, and window size
• UI available in 简体中文, English, 日本語, 한국어, and 繁體中文, switchable instantly from Help → Language
• Command line: strfind-cli.exe --cli --root DIR --query STR --json

Privacy:

StrFind only reads files in folders you choose, and every search runs on your PC. The app does not connect to the internet, collect telemetry, require an account, or upload file names or contents to any server. Settings stay on your device.

System requirements:

• Windows 10 version 2004 (build 19041) or later, or Windows 11
• x64 processor
• 1 GB RAM
• About 20 MB disk space
• 1024 × 768 or higher resolution

Notes:

• The UI starts in Simplified Chinese and can be switched to English, 日本語, 한국어, or 繁體中文 from Help → Language.
• Search is read-only; there is no find-and-replace.
• Open with requires the editor to be installed; StrFind does not bundle or install third-party software.
```

## Product features

```
Match counts and hit lines per file
Context preview with highlighted matches
Open hits at the line in your favorite editor
Literal, regex, whole-word, case matching
Include/exclude filters; skip binary files
Detects UTF-8, UTF-16, and GBK text
Multithreaded search with instant stop
Five UI languages, switch instantly
Fully local; no network, no ads
```

## Keywords

```
string search
file search
code search
text finder
grep
regex
developer tool
```

## Screenshot captions

Upload the four images in `screenshots/en-US/` in this order:

| # | File | Caption |
|---|---|---|
| 1 | `01-results.png` | Match counts per file with a context preview |
| 2 | `02-code-search.png` | Search code and text across folders with live results |
| 3 | `03-regex.png` | Use regular expressions for precise matching |
| 4 | `04-file-filters.png` | Narrow results to Markdown files with include filters |

## What's new in this version (1.0.1)

Bug fixes only; the UI and workflow are unchanged from 1.0.0.

- More reliable "Open with": fixed cases where the chosen app did not launch. Notepad and Notepad++ now open the selected file and bring their window to the front. Also fixed the right-click menu occasionally appearing twice.
- The line-number column on the selected row of the match list no longer shifts to the far right (looking as if it disappeared).
- The highlighted hit line in the context preview now spans exactly the whole line, without shifting a few characters or spilling into the next line.
- The caret appears in the search box immediately after launch, so you can start typing.
- Fixed "Open terminal here" opening an invisible console window.
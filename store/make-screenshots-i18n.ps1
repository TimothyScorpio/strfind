# make-screenshots-i18n.ps1 -- capture the four Store screenshots in each of the
# five UI languages supported by StrFind, at 1920x1080.
#
# The app's --shot / --shot-file / --shot-hit switches are QA-only.  A throwaway
# config is used for every capture because the app saves window geometry on exit.
# Pass a *neutral* -Root (for example C:\StrFindDemo\shop-app) so the screenshots
# do not expose a developer's personal user-profile path.
param(
    [string]$Exe = "",
    [string]$Root = "",
    [string]$OutBase = ""
)

$ErrorActionPreference = "Stop"
$scriptDir = $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($Exe)) { $Exe = Join-Path $scriptDir "..\native\dist-store\StrFindCli.exe" }
if ([string]::IsNullOrWhiteSpace($Root)) { $Root = Join-Path $scriptDir "demo-project" }
if ([string]::IsNullOrWhiteSpace($OutBase)) { $OutBase = Join-Path $scriptDir "listing\screenshots" }

$Exe = [System.IO.Path]::GetFullPath($Exe)
$Root = [System.IO.Path]::GetFullPath($Root)
$OutBase = [System.IO.Path]::GetFullPath($OutBase)
if (-not (Test-Path $Exe)) { throw "exe not found: $Exe" }
if (-not (Test-Path $Root)) { throw "demo project not found: $Root (run: python store\make-demo.py)" }
New-Item -ItemType Directory -Force -Path $OutBase | Out-Null
$shotDir = Join-Path $scriptDir ".shots"
New-Item -ItemType Directory -Force -Path $shotDir | Out-Null

Add-Type -AssemblyName System.Drawing

function Normalize-Shot([string]$path) {
    $img = [System.Drawing.Image]::FromFile($path)
    try {
        if ($img.Width -eq 1920 -and $img.Height -eq 1080) { return }
        $bmp = New-Object System.Drawing.Bitmap 1920, 1080
        $g = [System.Drawing.Graphics]::FromImage($bmp)
        $g.Clear([System.Drawing.Color]::FromArgb(244, 245, 247))
        $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
        $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
        $scale = [Math]::Min(1920.0 / $img.Width, 1080.0 / $img.Height)
        $w = [int]($img.Width * $scale)
        $h = [int]($img.Height * $scale)
        $g.DrawImage($img, [int]((1920 - $w) / 2), [int]((1080 - $h) / 2), $w, $h)
        $g.Dispose()
        $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
        $bmp.Dispose()
    } finally {
        $img.Dispose()
    }
}

function New-RunConfig([string]$language, [bool]$regex = $false) {
    $base = Join-Path $shotDir "config-1920.json"
    $j = Get-Content -LiteralPath $base -Raw | ConvertFrom-Json
    $j | Add-Member -NotePropertyName language -NotePropertyValue $language -Force
    $j.options.use_regex = $regex
    $j.recent_dirs = @()
    $j.recent_queries = @()
    $suffix = if ($regex) { "-regex" } else { "" }
    $run = Join-Path $shotDir ("run-" + $language + $suffix + ".json")
    $json = $j | ConvertTo-Json -Depth 10
    [System.IO.File]::WriteAllText($run, $json, (New-Object System.Text.UTF8Encoding($false)))
    return $run
}

function Capture([string]$config, [string]$query, [int]$file, [int]$hit, [string]$outFile, [string[]]$extra = @()) {
    $env:STRFIND_CONFIG = $config
    $cliArgs = @("--shot", $outFile, "--root", $Root, "--query", $query,
                 "--shot-file", "$file", "--shot-hit", "$hit") + $extra
    for ($attempt = 1; $attempt -le 3; $attempt++) {
        $text = & $Exe @cliArgs
        $flat = ($text -join "`n")
        $mFiles = [regex]::Match($flat, 'file-rows=([0-9]+)')
        $mHits = [regex]::Match($flat, 'hit-rows=([0-9]+)')
        $ok = $mFiles.Success -and $mHits.Success -and
              [int]$mFiles.Groups[1].Value -gt 0 -and [int]$mHits.Groups[1].Value -gt 0
        if ($ok -or $attempt -eq 3) { break }
        Write-Host ("  retry {0}: {1}" -f $attempt, (Split-Path $outFile -Leaf))
    }
    Normalize-Shot $outFile
    Write-Host ("  {0}" -f $outFile)
}

$langs = @("zh-CN", "en-US", "ja-JP", "ko-KR", "zh-TW")
foreach ($lang in $langs) {
    $dir = Join-Path $OutBase $lang
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    $cfg = New-RunConfig $lang
    $regexCfg = New-RunConfig $lang $true
    $cjkIndex = ($lang -eq "zh-CN" -or $lang -eq "zh-TW")
    # Keep this script ASCII-only: Windows PowerShell 5.1 reads .ps1 as ANSI.
    # The Chinese query comes from a UTF-8 file instead of a literal.
    if ($cjkIndex) {
        $indexQuery = (Get-Content -LiteralPath (Join-Path $scriptDir "query-chinese.txt") -Raw -Encoding UTF8).Trim()
    } else {
        $indexQuery = "index"
    }

    Write-Host ("[{0}]" -f $lang)
    Capture $cfg "TODO" 8 0 (Join-Path $dir "01-results.png")
    Capture $cfg $indexQuery 0 0 (Join-Path $dir "02-code-search.png")
    Capture $regexCfg 'TODO[:\s]' 0 0 (Join-Path $dir "03-regex.png")
    Capture $cfg "TODO" 0 0 (Join-Path $dir "04-file-filters.png") -extra @("--include", "*.md")
}

Write-Host "screenshots:"
Get-ChildItem -LiteralPath $OutBase -Recurse -Filter *.png | ForEach-Object {
    $img = [System.Drawing.Image]::FromFile($_.FullName)
    try { "{0}  {1}x{2}  {3:N0} bytes" -f $_.FullName, $img.Width, $img.Height, $_.Length }
    finally { $img.Dispose() }
}

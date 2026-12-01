# make-screenshots.ps1 -- capture the four Store listing screenshots from the
# real app, at 1920x1080 (Store requires desktop screenshots >= 1366x768).
#
# The app exposes --shot / --shot-file / --shot-hit for QA.  A throwaway copy of
# the config is used for every capture because the app saves window geometry on
# exit; the checked-in configs stay pristine.
param(
    [string]$Exe = "",
    [string]$Root = "",
    [string]$OutDir = ""
)

$ErrorActionPreference = "Stop"
# Do NOT name this $root: variable names are case-insensitive and it would
# overwrite the -Root parameter, making the capture scan the whole store folder.
$scriptDir = $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($Exe)) { $Exe = Join-Path $scriptDir "..\native\dist-store\StrFindCli.exe" }
if ([string]::IsNullOrWhiteSpace($Root)) { $Root = Join-Path $scriptDir "demo-project" }
if ([string]::IsNullOrWhiteSpace($OutDir)) { $OutDir = Join-Path $scriptDir "listing\screenshots" }

$Exe = [System.IO.Path]::GetFullPath($Exe)
$Root = [System.IO.Path]::GetFullPath($Root)
$OutDir = [System.IO.Path]::GetFullPath($OutDir)
if (-not (Test-Path $Exe)) { throw "exe not found: $Exe" }
if (-not (Test-Path $Root)) { throw "demo project not found: $Root (run: python store\make-demo.py)" }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$shotDir = Join-Path $scriptDir ".shots"
New-Item -ItemType Directory -Force -Path $shotDir | Out-Null

function Normalize-Shot([string]$path) {
    Add-Type -AssemblyName System.Drawing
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

function Capture([string]$config, [string]$query, [int]$file, [int]$hit, [string]$outFile, [string[]]$extra = @()) {
    $runConfig = Join-Path $shotDir "run-config.json"
    Copy-Item -LiteralPath $config -Destination $runConfig -Force
    $env:STRFIND_CONFIG = $runConfig
    $cliArgs = @("--shot", $outFile, "--root", $Root, "--query", $query,
                 "--shot-file", "$file", "--shot-hit", "$hit") + $extra
    # The app prints a selfcheck line per capture; retry when a window-paint race
    # produced an empty capture (list rows or hit rows missing).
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
    Write-Host ("  {0}" -f (Split-Path $outFile -Leaf))
    Normalize-Shot $outFile
}

$base = Join-Path $shotDir "config-1920.json"
$regex = Join-Path $shotDir "config-regex-1920.json"
if (-not (Test-Path $base)) { throw "missing $base" }
if (-not (Test-Path $regex)) { throw "missing $regex" }

# Keep this script ASCII: Windows PowerShell 5.1 reads .ps1 with the system ANSI
# code page, so a Chinese literal here becomes mojibake before the native exe
# ever sees it.  The query lives in a UTF-8 file instead.
$zhFile = Join-Path $scriptDir "query-chinese.txt"
if (-not (Test-Path $zhFile)) { throw "missing $zhFile" }
$zhQuery = (Get-Content -LiteralPath $zhFile -Raw -Encoding UTF8).Trim()

Capture $base "TODO" 8 0 (Join-Path $OutDir "01-search-results.png")
Capture $base $zhQuery 0 0 (Join-Path $OutDir "02-chinese-search.png")
Capture $regex 'TODO[:\s]' 0 0 (Join-Path $OutDir "03-regex-search.png")
Capture $base "TODO" 0 0 (Join-Path $OutDir "04-file-filters.png") -extra @("--include", "*.md")

Write-Host "screenshots:"
Get-ChildItem -LiteralPath $OutDir -Filter *.png | ForEach-Object {
    Write-Host ("  {0}  {1:N0} bytes" -f $_.Name, $_.Length)
}

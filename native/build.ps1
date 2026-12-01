# build.ps1 -- build StrFind into ONE zero-dependency exe with MSVC.
#
# NOTE: keep this file pure ASCII. Windows PowerShell 5.1 reads .ps1 with the
# system ANSI code page (GBK on zh-CN machines); a Chinese comment can decode
# into a stray backslash and silently join two lines -- the same trap
# strfind's run_strfind.bat documents. Put Chinese text in README.md instead.
#
# Key flags:
#   /MT                     static CRT -> no VC++ redistributable, no vcruntime140.dll
#   /SUBSYSTEM:WINDOWS + /ENTRY:mainCRTStartup
#                           double-click shows no console, --cli still works
#   /OPT:REF /OPT:ICF       strip unused code, no PDB shipped -> smallest size
#   /GS /guard:cf /DYNAMICBASE /NXCOMPAT
#                           standard mitigations on
# Only Windows built-in DLLs are imported (user32/gdi32/comdlg32/advapi32/...).
param(
    [string]$Out = "dist\StrFind.exe",
    [ValidateSet("Release", "Debug")] [string]$Config = "Release",
    # -Store compiles the Microsoft Store edition: no donation QR code in the
    # About window.  Only the packaged build is affected; the standalone exe is
    # byte-for-byte the same build path otherwise.
    [switch]$Store
)

$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
Set-Location $root

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vcvars = $null
if (Test-Path $vswhere) {
    $install = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($install) { $vcvars = Join-Path $install "VC\Auxiliary\Build\vcvars64.bat" }
}
if (-not $vcvars -or -not (Test-Path $vcvars)) {
    foreach ($d in @("C:", "D:", "E:")) {
        foreach ($ed in @("Professional", "Community", "Enterprise", "BuildTools")) {
            $p = "$d\Program Files\Microsoft Visual Studio\2022\$ed\VC\Auxiliary\Build\vcvars64.bat"
            if (Test-Path $p) { $vcvars = $p; break }
        }
        if ($vcvars) { break }
    }
}
if (-not $vcvars -or -not (Test-Path $vcvars)) {
    throw "vcvars64.bat not found (VS2022 C++ workload required)"
}

$sources = @(Get-ChildItem -Path (Join-Path $root "src") -Filter *.cpp | ForEach-Object { "src\" + $_.Name })
if ($sources.Count -eq 0) { throw "no .cpp under src\" }

$objDir = ".buildtmp\obj"
New-Item -ItemType Directory -Force -Path (Split-Path $Out), $objDir | Out-Null
if (Test-Path $objDir) { Remove-Item (Join-Path $objDir "*.obj") -Force -ErrorAction SilentlyContinue }

if ($Config -eq "Release") {
    $opt = "/O2 /DNDEBUG"
    $link = "/OPT:REF /OPT:ICF"
} else {
    $opt = "/Od /Zi /FS"
    $link = ""
}

$libs = "user32.lib gdi32.lib shell32.lib ole32.lib uuid.lib comdlg32.lib advapi32.lib comctl32.lib shlwapi.lib gdiplus.lib"
$common = "/nologo /std:c++17 /utf-8 /EHsc /W3 /MT /GS /guard:cf /bigobj /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS"
if ($Store) { $common += " /DSF_STORE_BUILD" }
$commonLink = "/link $link /GUARD:CF /DYNAMICBASE /NXCOMPAT /MANIFEST:EMBED " + $libs

# ---- 1) compile once to .obj (plus the .rc resource: icon + VERSIONINFO)
$compile = 'call "' + $vcvars + '" >nul 2>&1 && cd /d "' + $root + '" && cl ' + $common + ' ' + $opt +
           ' /c /Fo"' + $objDir + '\\" ' + ($sources -join " ") +
           ' && rc /nologo /fo "' + $objDir + '\\strfind.res" "src\strfind.rc"'
Write-Host ("compiling {0} source files{1} ..." -f $sources.Count, $(if ($Store) { " (Microsoft Store edition)" } else { "" }))
cmd /c $compile 2>&1 | ForEach-Object { "$_" }
if ($LASTEXITCODE -ne 0) { Write-Host "COMPILE FAILED"; exit $LASTEXITCODE }

$objs = (Get-ChildItem -Path (Join-Path $root $objDir) -Filter *.obj | ForEach-Object { '"' + $_.FullName + '"' }) -join " "
$res = '"' + (Join-Path $root (Join-Path $objDir "strfind.res")) + '"'
if (Test-Path (Join-Path $root (Join-Path $objDir "strfind.res"))) { $objs += " " + $res }

# ---- 2) link two targets from the same objects:
#        StrFind.exe     /SUBSYSTEM:WINDOWS  double-click opens the UI, no console flash
#        StrFindCli.exe  /SUBSYSTEM:CONSOLE  for cmd / PowerShell / CI (waits, redirectable)
$guiOut = Join-Path $root $Out
$cliOut = Join-Path (Split-Path $guiOut) "StrFindCli.exe"
$objWorking = Join-Path $root $objDir
$linkLog = Join-Path $objWorking "link.log"

# Same "cmd /c <one string>" shape as the compile step. Wrapping it in an extra
# .bat made PowerShell re-escape the embedded quotes and the linker got garbage.
function Get-LinkCmd($vcvarsPath, $workingDir, $objList, $outPath, $commonOpts, $commonLinkOpts, $subsys, $logPath) {
    $inner = 'cl ' + $commonOpts + ' ' + $objList + ' /Fe:"' + $outPath + '" ' + $commonLinkOpts
    $inner = $inner + ' /SUBSYSTEM:' + $subsys + ' /ENTRY:mainCRTStartup'
    $outer = 'call "' + $vcvarsPath + '" >nul 2>&1 && cd /d "' + $workingDir + '" && ' + $inner
    return $outer + ' > "' + $logPath + '" 2>&1'
}

function Invoke-Link($cmd, $label, $logPath) {
    Write-Host ("linking {0} ..." -f $label)
    cmd /c $cmd 2>&1 | ForEach-Object { "$_" }
    $code = $LASTEXITCODE
    if (Test-Path $logPath) {
        Get-Content -LiteralPath $logPath | ForEach-Object { "$_" }
        Remove-Item $logPath -Force -ErrorAction SilentlyContinue
    }
    return $code
}

$rcGui = Invoke-Link (Get-LinkCmd $vcvars $objWorking $objs $guiOut ($common + ' ' + $opt) $commonLink "WINDOWS" $linkLog) "StrFind.exe (GUI)" $linkLog
if ($rcGui -ne 0) { Write-Host "LINK(GUI) FAILED (exit $rcGui)"; exit $rcGui }
$rcCli = Invoke-Link (Get-LinkCmd $vcvars $objWorking $objs $cliOut ($common + ' ' + $opt) $commonLink "CONSOLE" $linkLog) "StrFindCli.exe (console)" $linkLog
if ($rcCli -ne 0) { Write-Host "LINK(CLI) FAILED (exit $rcCli)"; exit $rcCli }

foreach ($p in @($guiOut, $cliOut)) {
    if (-not (Test-Path $p)) { continue }
    Get-ChildItem -Path (Split-Path $p) -Filter *.pdb -ErrorAction SilentlyContinue | Remove-Item -Force
    Get-ChildItem -Path (Split-Path $p) -Filter *.exp -ErrorAction SilentlyContinue | Remove-Item -Force
    Get-ChildItem -Path (Split-Path $p) -Filter *.lib -ErrorAction SilentlyContinue | Remove-Item -Force
    $fi = Get-Item $p
    Write-Host ("DONE: {0}  {1:N0} bytes ({2:N2} MB)" -f $fi.FullName, $fi.Length, ($fi.Length / 1MB))
}

Write-Host "imported DLLs (StrFind.exe):"
# temp .bat so vcvars + dumpbin share one cmd session; avoids PowerShell quote mangling
$depBat = Join-Path $root ".buildtmp\deps.bat"
Set-Content -Path $depBat -Value "@echo off" -Encoding ASCII
Add-Content -Path $depBat -Value ('call "' + $vcvars + '" >nul 2>&1') -Encoding ASCII
Add-Content -Path $depBat -Value ('dumpbin /dependents "' + $guiOut + '" > "' + $depBat + '.log" 2>&1') -Encoding ASCII
& cmd /c $depBat 2>&1 | Out-Null
if (Test-Path ($depBat + ".log")) {
    Get-Content ($depBat + ".log") | ForEach-Object { if ($_.ToString() -match "^\s+\S+\.dll") { "  " + $_.ToString().Trim() } }
    Remove-Item ($depBat + ".log") -Force -ErrorAction SilentlyContinue
}
Remove-Item $depBat -Force -ErrorAction SilentlyContinue

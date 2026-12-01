# verify-package.ps1 -- sanity-check the built MSIX without installing it.
#
#   powershell -ExecutionPolicy Bypass -File store\verify-package.ps1
#   ... -Msix store\out\StrFind_1.0.1.0_x64.msix -ExpectVersion 1.0.1.0
#
# Checks: package unpacks, manifest has no {{TOKENS}}, required assets exist,
# resources.pri exists, both exes report the expected version, and the packaged
# CLI selfcheck exits 0.  It does NOT replace the Windows App Certification Kit
# (which needs elevation) or a Store certification run.
param(
    [string]$Msix = "",
    [string]$ExpectVersion = "1.0.1.0",
    [switch]$KeepUnpacked
)

$ErrorActionPreference = "Stop"
$scriptDir = $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($Msix)) {
    $Msix = Join-Path $scriptDir "out\StrFind_${ExpectVersion}_x64.msix"
}
$Msix = [System.IO.Path]::GetFullPath($Msix)
if (-not (Test-Path $Msix)) { throw "package not found: $Msix (run build-store.ps1 first)" }

$sdkRoot = Join-Path ${env:ProgramFiles(x86)} "Windows Kits\10\bin"
$sdk = Get-ChildItem -Path $sdkRoot -Directory |
    Where-Object { $_.Name -match '^10\.\d+\.\d+\.\d+$' -and (Test-Path (Join-Path $_.FullName "x64\makeappx.exe")) } |
    Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1
if (-not $sdk) { throw "Windows SDK makeappx.exe not found" }
$makeappx = Join-Path $sdk.FullName "x64\makeappx.exe"
$makepri = Join-Path $sdk.FullName "x64\makepri.exe"

$outDir = Join-Path $scriptDir "out"
$unpacked = Join-Path $outDir "verify-unpacked"
if (Test-Path $unpacked) { Remove-Item -LiteralPath $unpacked -Recurse -Force }
New-Item -ItemType Directory -Force -Path $unpacked | Out-Null

$failures = New-Object System.Collections.Generic.List[string]
function Check([bool]$ok, [string]$what) {
    if ($ok) { Write-Host "  [ OK ] $what" } else { Write-Host "  [FAIL] $what"; $failures.Add($what) }
}

Write-Host "unpacking $([System.IO.Path]::GetFileName($Msix)) ..."
& $makeappx unpack /p $Msix /d $unpacked /o | Out-Null
Check ($LASTEXITCODE -eq 0) "makeappx unpack"

$manifestPath = Join-Path $unpacked "AppxManifest.xml"
Check (Test-Path $manifestPath) "AppxManifest.xml present"

$manifestText = Get-Content -LiteralPath $manifestPath -Raw -Encoding UTF8
Check (-not $manifestText.Contains("{{")) "manifest has no template tokens"

[xml]$manifest = $manifestText
$identity = $manifest.Package.Identity
$target = $manifest.Package.Dependencies.TargetDeviceFamily
Write-Host ("  identity : {0} / {1} / {2} / {3}" -f $identity.Name, $identity.Publisher, $identity.Version, $identity.ProcessorArchitecture)
Check ($identity.Version -eq $ExpectVersion) "package version is $ExpectVersion"
Check ($identity.ProcessorArchitecture -eq "x64") "processor architecture is x64"
Check ($target.Name -eq "Windows.Desktop") "target device family is Windows.Desktop"
Check ($manifest.Package.Capabilities.Capability.Name -contains "runFullTrust") "runFullTrust declared"
Check (-not $manifestText.Contains("unvirtualizedResources")) "no unvirtualizedResources"

$required = @(
    "StrFind.exe",
    "StrFindCli.exe",
    "resources.pri",
    "Assets\StoreLogo.png",
    "Assets\Square44x44Logo.png",
    "Assets\Square150x150Logo.png",
    "Assets\Wide310x150Logo.png",
    "Assets\Square310x310Logo.png",
    "Assets\Square71x71Logo.png"
)
foreach ($rel in $required) { Check (Test-Path (Join-Path $unpacked $rel)) "payload: $rel" }

$exe = Join-Path $unpacked "StrFind.exe"
$cli = Join-Path $unpacked "StrFindCli.exe"
$vi = (Get-Item -LiteralPath $exe).VersionInfo
Check ($vi.FileVersion -eq $ExpectVersion) "StrFind.exe FileVersion is $ExpectVersion"
$cliVersion = (& $cli --version | Out-String).Trim()
$shortVersion = ($ExpectVersion.Split('.')[0..2] -join '.')
Check ($cliVersion -eq "StrFind $shortVersion") "StrFindCli.exe --version reports $shortVersion"

Write-Host "running packaged selfcheck ..."
$selfcheck = & $cli --selfcheck 2>&1 | Out-String
$selfcheckCode = $LASTEXITCODE
Write-Host $selfcheck.Trim()
Check ($selfcheckCode -eq 0) "packaged --selfcheck exit code 0"
Check ($selfcheck -match '"ok": true') "selfcheck reports ok"

if (-not $KeepUnpacked) {
    Remove-Item -LiteralPath $unpacked -Recurse -Force -ErrorAction SilentlyContinue
}

Write-Host ""
if ($failures.Count -eq 0) {
    Write-Host "VERIFY OK: $Msix"
    exit 0
}
Write-Host ("VERIFY FAILED: {0} check(s)" -f $failures.Count)
$failures | ForEach-Object { Write-Host "  - $_" }
exit 1

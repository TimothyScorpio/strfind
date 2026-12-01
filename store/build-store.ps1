# build-store.ps1 -- build the StrFind Microsoft Store package (MSIX).
#
# ASCII-only on purpose: Windows PowerShell 5.1 reads .ps1 with the system ANSI
# code page (GBK here), so Chinese comments would silently corrupt the script.
# Chinese text lives in store/listing/description.txt and the .md docs.
#
#   powershell -ExecutionPolicy Bypass -File store\build-store.ps1
#   powershell -ExecutionPolicy Bypass -File store\build-store.ps1 -SelfSign -Install
#
# The default identity below is a LOCAL TEST identity.  For a real Store
# submission replace -IdentityName / -Publisher / -DisplayName with the exact
# values from Partner Center (View app identity details).  Store MSIX packages
# do NOT need to be signed: Microsoft re-signs them after certification.
param(
    [string]$Version = "1.0.1.0",
    [string]$IdentityName = "StrFind.Test",
    [string]$Publisher = "CN=StrFind Test",
    [string]$DisplayName = "StrFind",
    [string]$PublisherDisplayName = "StrFind",
    [string]$ShortName = "StrFind",
    [string]$CliAlias = "strfind-cli.exe",
    [string]$Description = "",
    [ValidateSet("x64")] [string]$Arch = "x64",
    [switch]$SkipBuild,
    [switch]$SelfSign,
    [switch]$Install
)

$ErrorActionPreference = "Stop"
$root = $PSScriptRoot                  # strfind\store
$project = Split-Path $root -Parent     # strfind
$native = Join-Path $project "native"
$dist = Join-Path $native "dist-store"
$out = Join-Path $root "out"
$layout = Join-Path $out "layout"
$assets = Join-Path $root "assets"
$template = Join-Path $root "AppxManifest.template.xml"

function XmlEscape([string]$s) {
    return [System.Security.SecurityElement]::Escape($s)
}

function Find-SdkTool([string]$name) {
    $sdkRoot = Join-Path ${env:ProgramFiles(x86)} "Windows Kits\10\bin"
    $dirs = Get-ChildItem -Path $sdkRoot -Directory -ErrorAction SilentlyContinue |
        Where-Object { $_.Name -match '^10\.\d+\.\d+\.\d+$' } |
        Sort-Object { [version]$_.Name } -Descending
    foreach ($d in $dirs) {
        $p = Join-Path (Join-Path $d.FullName "x64") $name
        if (Test-Path $p) { return $p }
    }
    throw "$name not found under $sdkRoot (install the Windows 10/11 SDK)"
}

# ---- manifest sanity checks (fail before a confusing makeappx error)
if ($IdentityName -notmatch '^[A-Za-z0-9][A-Za-z0-9.\-]{2,49}$') {
    throw "IdentityName must be 3-50 chars: letters, digits, '.' or '-', starting alphanumeric"
}
if (-not $Publisher.StartsWith("CN=")) {
    throw "Publisher must be the exact Partner Center DN, e.g. 'CN=Contoso Ltd, O=Contoso, C=US'"
}
if ($Version -notmatch '^\d{1,5}\.\d{1,5}\.\d{1,5}\.0$') {
    throw "Version must be four dot-separated integers with the last section 0, e.g. 1.0.1.0"
}
foreach ($part in $Version.Split('.')[0..2]) {
    if ([int]$part -gt 65535) { throw "Version section exceeds 65535" }
}
if ($PublisherDisplayName.Length -gt 50) { throw "PublisherDisplayName is limited to 50 characters" }
if ($DisplayName.Length -gt 256) { throw "DisplayName is too long" }
if ($ShortName.Length -gt 50) { throw "ShortName is limited to 50 characters" }
if ($CliAlias -notmatch '^[A-Za-z0-9].*\.exe$' -or $CliAlias.Length -gt 30) {
    throw "CliAlias must be an .exe alias of at most 30 characters"
}

if ([string]::IsNullOrWhiteSpace($Description)) {
    $descFile = Join-Path $root "listing\description.txt"
    if (Test-Path $descFile) {
        $Description = (Get-Content -LiteralPath $descFile -Raw -Encoding UTF8).Trim()
    } else {
        $Description = "StrFind string search for Windows"
    }
}
if ($Description.Length -gt 256) { throw "Description is limited to 256 characters by the manifest schema" }
if ($DisplayName.Length -gt 256) { throw "DisplayName is too long" }

# ---- 1) compile the Store edition
if (-not $SkipBuild) {
    Write-Host "==> building native Store edition"
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $native "build.ps1") `
        -Store -Out "dist-store\StrFind.exe"
    if ($LASTEXITCODE -ne 0) { throw "native build failed (exit $LASTEXITCODE)" }
}
foreach ($exe in @("StrFind.exe", "StrFindCli.exe")) {
    if (-not (Test-Path (Join-Path $dist $exe))) { throw "missing $dist\$exe; run build.ps1 -Store first" }
}

# ---- 2) lay out the package.  Only remove our own generated entries: `out` may
#         also contain user files such as WACK's result.xml (which can be locked
#         by the certification tool and must not be deleted by a rebuild).
if (-not (Test-Path $out)) { New-Item -ItemType Directory -Force -Path $out | Out-Null }
foreach ($generated in @($layout, (Join-Path $out "cert"), (Join-Path $out "verify-unpacked"))) {
    if (Test-Path $generated) { Remove-Item -LiteralPath $generated -Recurse -Force }
}
Get-ChildItem -LiteralPath $out -Filter "*.msix" -File -ErrorAction SilentlyContinue |
    Remove-Item -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path $layout, (Join-Path $layout "Assets") | Out-Null
Copy-Item -LiteralPath (Join-Path $dist "StrFind.exe") -Destination $layout
Copy-Item -LiteralPath (Join-Path $dist "StrFindCli.exe") -Destination $layout
Get-ChildItem -LiteralPath $assets -Filter *.png | Where-Object { $_.Name -ne "master-2048.png" } |
    ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $layout "Assets") }
if (-not (Test-Path (Join-Path $layout "Assets\StoreLogo.png"))) {
    throw "assets missing: run: python store\make-assets.py"
}

# ---- 3) fill the manifest
$tokens = @{
    "{{IDENTITY_NAME}}"         = $IdentityName
    "{{PUBLISHER}}"             = $Publisher
    "{{VERSION}}"               = $Version
    "{{ARCH}}"                  = $Arch
    "{{DISPLAY_NAME}}"          = $DisplayName
    "{{PUBLISHER_DISPLAY_NAME}}" = $PublisherDisplayName
    "{{DESCRIPTION}}"           = $Description
    "{{SHORT_NAME}}"            = $ShortName
    "{{CLI_ALIAS}}"             = $CliAlias
}
$manifest = Get-Content -LiteralPath $template -Raw -Encoding UTF8
foreach ($key in $tokens.Keys) {
    $manifest = $manifest.Replace($key, (XmlEscape $tokens[$key]))
}
$manifestPath = Join-Path $layout "AppxManifest.xml"
$utf8NoBom = New-Object System.Text.UTF8Encoding($false)
[System.IO.File]::WriteAllText($manifestPath, $manifest, $utf8NoBom)

# ---- 4) resource index (logo target-size variants)
$makeappx = Find-SdkTool "makeappx.exe"
$makepri = Find-SdkTool "makepri.exe"
$priconfig = Join-Path $layout "priconfig.xml"
$priPath = Join-Path $layout "resources.pri"
& $makepri createconfig /cf $priconfig /dq zh-cn /o | Out-Null
if ($LASTEXITCODE -ne 0) { throw "makepri createconfig failed" }
& $makepri new /pr $layout /cf $priconfig /of $priPath /o | Out-Null
if ($LASTEXITCODE -ne 0) { throw "makepri new failed" }
if (Test-Path $priconfig) { Remove-Item -LiteralPath $priconfig -Force }
if (-not (Test-Path $priPath)) { throw "makepri did not produce resources.pri" }

# ---- 5) pack it
$msixName = "StrFind_${Version}_${Arch}.msix"
$msixPath = Join-Path $out $msixName
& $makeappx pack /d $layout /p $msixPath /o
if ($LASTEXITCODE -ne 0 -or -not (Test-Path $msixPath)) { throw "makeappx failed" }
Write-Host ("    {0}  {1:N0} bytes" -f $msixName, (Get-Item -LiteralPath $msixPath).Length)

# ---- 6) optional: self-sign for local installation
$signedPath = $null
if ($SelfSign) {
    Write-Host "==> creating a self-signed dev certificate (publisher: $Publisher)"
    $certDir = Join-Path $out "cert"
    New-Item -ItemType Directory -Force -Path $certDir | Out-Null
    $subject = $Publisher
    if (-not $subject.StartsWith("CN=")) { throw "-SelfSign requires -Publisher in 'CN=...' form" }

    # Generate the key in memory and export it ourselves.  New-SelfSignedCertificate
    # insists on creating a key container under %APPDATA%, which fails in a
    # sandboxed/read-only profile; CertificateRequest has no such requirement.
    Add-Type -AssemblyName System.Security
    $password = "StrFind!LocalTest"
    $rsa = [System.Security.Cryptography.RSA]::Create(2048)
    $request = New-Object System.Security.Cryptography.X509Certificates.CertificateRequest(
        $subject, $rsa,
        [System.Security.Cryptography.HashAlgorithmName]::SHA256,
        [System.Security.Cryptography.RSASignaturePadding]::Pkcs1)
    $request.CertificateExtensions.Add(
        (New-Object System.Security.Cryptography.X509Certificates.X509KeyUsageExtension(
            [System.Security.Cryptography.X509Certificates.X509KeyUsageFlags]::DigitalSignature, $true)))
    $oids = New-Object System.Security.Cryptography.OidCollection
    $oids.Add((New-Object System.Security.Cryptography.Oid("1.3.6.1.5.5.7.3.3"))) | Out-Null
    $request.CertificateExtensions.Add(
        (New-Object System.Security.Cryptography.X509Certificates.X509EnhancedKeyUsageExtension($oids, $false)))
    $cert = $request.CreateSelfSigned(
        [DateTimeOffset]::UtcNow.AddDays(-1),
        [DateTimeOffset]::UtcNow.AddYears(2))

    $pfx = Join-Path $certDir "StrFindTest.pfx"
    $cer = Join-Path $certDir "StrFindTest.cer"
    [System.IO.File]::WriteAllBytes($pfx,
        $cert.Export([System.Security.Cryptography.X509Certificates.X509ContentType]::Pfx, $password))
    [System.IO.File]::WriteAllBytes($cer,
        $cert.Export([System.Security.Cryptography.X509Certificates.X509ContentType]::Cert))

    $signedPath = Join-Path $out ("StrFind_${Version}_${Arch}_test.msix")
    Copy-Item -LiteralPath $msixPath -Destination $signedPath -Force
    $signtool = Find-SdkTool "signtool.exe"
    & $signtool sign /fd SHA256 /f $pfx /p $password /a /d "StrFind" $signedPath
    if ($LASTEXITCODE -ne 0) { throw "signtool failed" }
    & $signtool verify /pa /v $signedPath | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "signature verification failed" }
    Write-Host ("    test-signed: {0}" -f $signedPath)
}

# ---- 7) optional: trust the dev certificate and install the package
if ($Install) {
    if (-not $signedPath) { throw "-Install requires -SelfSign" }
    $cer = Join-Path $out "cert\StrFindTest.cer"
    Write-Host "==> trusting the dev certificate and installing (writes the CurrentUser cert store)"
    Import-Certificate -FilePath $cer -CertStoreLocation "Cert:\CurrentUser\TrustedPeople" | Out-Null
    Write-Host "==> installing $signedPath"
    Add-AppxPackage -Path $signedPath
    $pkg = Get-AppxPackage -Name $IdentityName
    if (-not $pkg) { throw "package did not register" }
    Write-Host ("    installed: {0} {1} ({2})" -f $pkg.Name, $pkg.Version, $pkg.PackageFullName)
    Write-Host "    launch:    Start-Process shell:AppsFolder\$($pkg.PackageFamilyName)!StrFind"
    Write-Host "    CLI:       strfind-cli.exe --version"
}

Write-Host ""
Write-Host "next:"
Write-Host "  Store upload  -> $msixPath (unsigned; Microsoft re-signs it)"
Write-Host "  local test    -> re-run with -SelfSign -Install, then launch from Start"
Write-Host "  listing copy  -> store\listing\ (screenshots, tile, hero, description)"
Write-Host "  submission    -> store\SUBMISSION-CHECKLIST.md"

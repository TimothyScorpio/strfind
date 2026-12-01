<#
    build_tests.ps1 —— 编译并运行 native/tests/test_main.cpp（StrFind 核心逻辑原生单元测试）

    用法：
        pwsh -File native/tests/build_tests.ps1            # 编译 + 运行
        pwsh -File native/tests/build_tests.ps1 -BuildOnly  # 只编译
        pwsh -File native/tests/build_tests.ps1 -Clean      # 删除 obj / exe

    只链接核心层，不链接 main.cpp 与 sf_gui*（界面代码不参与单测）。
    退出码 = 失败的断言数（0 = 全绿）。
#>
param(
    [switch]$BuildOnly,
    [switch]$Clean,
    [string]$Vcvars = 'D:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat'
)

$ErrorActionPreference = 'Stop'
$tests = $PSScriptRoot
$src = Join-Path (Split-Path $tests -Parent) 'src'
$obj = Join-Path $tests 'obj'
$exe = Join-Path $tests 'test_main.exe'

if (-not (Test-Path $Vcvars)) {
    # 兜底：用 vswhere 找任意版本的 VS 2022
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $vswhere) {
        $install = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($install) { $Vcvars = Join-Path $install 'VC\Auxiliary\Build\vcvars64.bat' }
    }
}
if (-not (Test-Path $Vcvars)) { throw "找不到 vcvars64.bat：$Vcvars" }

if ($Clean) {
    foreach ($p in @($obj, $exe, (Join-Path $tests 'test_main.obj'))) {
        if (Test-Path $p) { Remove-Item -Recurse -Force $p; Write-Host "removed $p" }
    }
    exit 0
}

$mods = @('sf_unicode', 'sf_strutil', 'sf_pathio', 'sf_text', 'sf_regex', 'sf_models',
          'sf_engine', 'sf_json', 'sf_config', 'sf_opener', 'sf_cli', 'sf_i18n')
$srcs = $mods | ForEach-Object { Join-Path $src "$_.cpp" }
foreach ($s in $srcs) { if (-not (Test-Path $s)) { throw "缺少源文件 $s" } }

if (-not (Test-Path $obj)) { New-Item -ItemType Directory -Path $obj | Out-Null }

# /utf-8：源码 UTF-8、执行字符集 UTF-8（中文提示语要能和 Python 侧逐字比对）
$common = '/nologo /std:c++17 /utf-8 /EHsc /W3 /MT /GS /bigobj /DUNICODE /D_UNICODE /D_CRT_SECURE_NO_WARNINGS'
$cl = 'call "' + $Vcvars + '" >nul 2>&1 && cd /d "' + $tests + '" && cl ' + $common +
      ' /I"' + $src + '" /O2 /Fo".\obj\\" test_main.cpp ' + ($srcs -join ' ') +
      ' /Fe:".\test_main.exe" /link user32.lib gdi32.lib shell32.lib ole32.lib advapi32.lib comctl32.lib 2>&1'

Write-Host "编译 test_main.cpp + $($mods.Count) 个核心模块 ..."
cmd /c $cl
if ($LASTEXITCODE -ne 0) { throw "编译失败（exit $LASTEXITCODE）" }
Write-Host "编译完成：$exe"

if ($BuildOnly) { exit 0 }

Write-Host '----------------------------------------------------------------'
& $exe
$code = $LASTEXITCODE
Write-Host '----------------------------------------------------------------'
Write-Host "test_main.exe 退出码 = $code（= 失败断言数）"
exit $code

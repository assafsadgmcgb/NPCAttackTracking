param(
    [string]$ToolsDirectory = (Join-Path $PSScriptRoot '../../功能插件/KTSB-Rebuild/tools')
)

$ErrorActionPreference = 'Stop'
$tools = (Resolve-Path -LiteralPath $ToolsDirectory).Path
$vc = Join-Path $tools 'msvc/VC/Tools/MSVC/14.51.36231'
$sdkHeaders = Join-Path $tools 'sdk-headers/c/Include/10.0.26100.0'
$sdkLib = Join-Path $tools 'sdk-x64/c'
$common = Join-Path $tools 'commonlibsse-ng-prebuilt-v7.2.0-all-msvc-cmake'
$fmt = Join-Path $tools 'fmt/fmt-12.1.0'
$spdlog = Join-Path $tools 'spdlog/spdlog-1.16.0'
$cl = Join-Path $vc 'bin/Hostx64/x64/cl.exe'
$build = Join-Path $PSScriptRoot 'build'

New-Item -ItemType Directory -Force $build | Out-Null
$env:PATH = "$(Split-Path $cl);$env:PATH"
$env:INCLUDE = "$vc/include;$sdkHeaders/um;$sdkHeaders/shared;$sdkHeaders/ucrt;$sdkHeaders/winrt"
$env:LIB = "$vc/lib/x64;$sdkLib/um/x64;$sdkLib/ucrt/x64"
$env:TMP = $build
$env:TEMP = $build

$includes = @(
    "$common/include", "$common/extern/openvr/headers", "$fmt/include", "$spdlog/include",
    "$tools/rapidcsv/rapidcsv-8.90/src", "$tools/dxmath/DirectXMath-apr2025/Inc",
    "$tools/dxtk/DirectXTK-oct2025/Inc"
) | ForEach-Object { "/I$_" }
$definitions = @(
    '/DENABLE_SKYRIM_SE=1', '/DENABLE_SKYRIM_AE=1', '/DENABLE_SKYRIM_VR=1',
    '/DHAS_SKYRIM_MULTI_TARGETING=1', '/DNOMINMAX', '/DSPDLOG_COMPILED_LIB',
    '/DSPDLOG_FMT_EXTERNAL', '/DNDEBUG'
)
$sources = Get-ChildItem -LiteralPath "$spdlog/src" -Filter '*.cpp' |
    Where-Object Name -NE 'bundled_fmtlib_format.cpp' |
    Select-Object -ExpandProperty FullName

Push-Location $build
try {
    & $cl /nologo /std:c++latest /Zc:preprocessor /Zc:__cplusplus /EHsc /utf-8 /MD /O2 /Z7 /LD `
        @definitions @includes "$PSScriptRoot/src/Plugin.cpp" @sources "$fmt/src/format.cc" /link `
        /DEBUG:FULL /OPT:REF /OPT:ICF "/OUT:$build/NPCAttackTracking.dll" `
        "$common/lib/CommonLibSSE.lib" "$common/lib/openvr_api.lib" `
        advapi32.lib bcrypt.lib d3d11.lib d3dcompiler.lib dbghelp.lib dxgi.lib ole32.lib version.lib user32.lib shell32.lib
    if ($LASTEXITCODE -ne 0) {
        throw 'NPCAttackTracking build failed'
    }
} finally {
    Pop-Location
}

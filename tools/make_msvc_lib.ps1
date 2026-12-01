<#!
  Generate an MSVC-linkable import library (x64, C ABI) from webglance.dll.

  Usage:
    powershell -ExecutionPolicy Bypass -File tools\make_msvc_lib.ps1 `
        -Dll build\webglance.dll -OutLib build\dist\embed\webglance.lib

  It uses the bundled MinGW gendef and llvm-dlltool, so no MSVC toolchain is required.

  从 webglance.dll 生成 MSVC 可链接的导入库（x64，C ABI）。
  用法：
    powershell -ExecutionPolicy Bypass -File tools\make_msvc_lib.ps1 `
        -Dll build\webglance.dll -OutLib build\dist\embed\webglance.lib
  依赖项目内 MinGW 的 gendef + llvm-dlltool；没有 MSVC 编译环境也能生成 .lib。
#>
param(
    [Parameter(Mandatory = $true)] [string] $Dll,
    [Parameter(Mandatory = $true)] [string] $OutLib
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$mingw = Join-Path $root "codeblocks-25.03mingw-nosetup\MinGW\bin"
$gendef = Join-Path $mingw "gendef.exe"
$dlltool = Join-Path $mingw "llvm-dlltool.exe"

if (-not (Test-Path -LiteralPath $Dll)) { throw "找不到 DLL：$Dll" }
if (-not (Test-Path -LiteralPath $gendef)) { throw "找不到 gendef：$gendef" }
if (-not (Test-Path -LiteralPath $dlltool)) { throw "找不到 llvm-dlltool：$dlltool" }

$dllFull = [System.IO.Path]::GetFullPath($Dll)
$outFull = [System.IO.Path]::GetFullPath($OutLib)
$outDir = Split-Path -Parent $outFull
if (-not (Test-Path -LiteralPath $outDir)) {
    New-Item -ItemType Directory -Path $outDir -Force | Out-Null
}

$work = Join-Path ([System.IO.Path]::GetTempPath()) ("webglance-def-" + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $work | Out-Null
try {
    Push-Location $work
    & $gendef $dllFull
    if ($LASTEXITCODE -ne 0) { throw "gendef 失败（exit=$LASTEXITCODE）" }
    $base = [System.IO.Path]::GetFileNameWithoutExtension($dllFull)
    $def = Join-Path $work "${base}.def"
    if (-not (Test-Path -LiteralPath $def)) { throw "gendef 没有生成 $def" }
    & $dlltool -m i386:x86-64 -d $def -l $outFull
    if ($LASTEXITCODE -ne 0) { throw "llvm-dlltool 失败（exit=$LASTEXITCODE）" }
    Pop-Location
} finally {
    if ((Get-Location).Path -eq $work) { Pop-Location }
    Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
}

$item = Get-Item -LiteralPath $outFull
Write-Output ("MSVC 导入库：{0}  {1} 字节" -f $item.FullName, $item.Length)

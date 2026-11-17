# 一键构建（MinGW g++ 14.2 + CMake + Ninja，工具链来自 Code::Blocks 包）

$ErrorActionPreference = 'Stop'

$root    = $PSScriptRoot
# 工具链不随仓库分发：优先用显式环境变量，其次复用本机 mini-ele 的 Code::Blocks MinGW。
$mingwBin = $env:WEBGLANCE_MINGW_BIN
if (-not $mingwBin) {
    $mingwBin = "C:\Users\LyuRongjian\Projects\mini-ele\codeblocks-25.03mingw-nosetup\MinGW\bin"
}

if (-not (Test-Path -LiteralPath (Join-Path $mingwBin "g++.exe"))) {
    Write-Error "找不到 MinGW 工具链：$mingwBin`n请检查路径或改用系统安装的 MinGW/CMake。"
    exit 1
}

$env:PATH = "$mingwBin;" + $env:PATH

Push-Location $root
try {
    cmake -S $root -B (Join-Path $root "build") -G Ninja -DCMAKE_BUILD_TYPE=Release -DWEBGLANCE_WAMR_SIMD=ON -DWEBGLANCE_WAMR_GC=ON
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    cmake --build (Join-Path $root "build")
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    $exe = Join-Path $root "build\webglance.exe"
    if (Test-Path -LiteralPath $exe) {
        $sizeMb = [math]::Round((Get-Item -LiteralPath $exe).Length / 1MB, 2)
        Write-Host ""
        Write-Host "构建成功：$exe ($sizeMb MB)" -ForegroundColor Green
        Write-Host "运行：  .\build\webglance.exe" -ForegroundColor Green
        Write-Host "导出：  .\build\webglance.exe --dump frame.png" -ForegroundColor Green
        Write-Host "换解析器：.\build\webglance.exe --parser lexbor --dump frame_lexbor.png" -ForegroundColor Green
    }
}
finally {
    Pop-Location
}

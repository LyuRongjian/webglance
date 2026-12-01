# One-click construction (MinGW g+14.2 + CMake + Ninja, tool chain from Code::Blocks package)
# 一键构建（MinGW g++ 14.2 + CMake + Ninja，工具链来自 Code::Blocks 包）

$ErrorActionPreference = 'Stop'

$root    = $PSScriptRoot
# The tool chain is not submitted with the repository: priority visible environment variable, with sub-item Code: :Blocks MinGW, and eventually back to this machine Mini-ele.
# 工具链不随仓库提交：优先显式环境变量，其次项目内 Code::Blocks MinGW，最后回退到本机 mini-ele。
$mingwBin = $env:WEBGLANCE_MINGW_BIN
$localMingw = Join-Path $root "codeblocks-25.03mingw-nosetup\MinGW\bin"
if ((-not $mingwBin) -and (Test-Path -LiteralPath (Join-Path $localMingw "g++.exe"))) {
    $mingwBin = $localMingw
}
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
    cmake -S $root -B (Join-Path $root "build") -G Ninja -DCMAKE_BUILD_TYPE=Release -DWEBGLANCE_WAMR_SIMD=ON -DWEBGLANCE_WAMR_GC=ON -DCMAKE_C_COMPILER="$mingwBin\gcc.exe" -DCMAKE_CXX_COMPILER="$mingwBin\g++.exe"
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

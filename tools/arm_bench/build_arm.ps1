# 用 Zig 自带的交叉工具链把 glanceasy + arm_bench 编成 RV1106 可运行的静态 ELF。
# 用法（在仓库根目录）：
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\arm_bench\build_arm.ps1
param(
  [string]$Zig = "C:\Users\LyuRongjian\Tools\zig\zig.exe",
  [string]$OutDir = "build\arm",
  [switch]$NoSimd
)
$ErrorActionPreference = "Continue"
$repo = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
Set-Location $repo
if (-not (Test-Path $Zig)) { throw "zig not found: $Zig" }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

$target = @("-target", "arm-linux-musleabihf", "-mcpu=cortex_a7", "-O3", "-DNDEBUG",
            "-DGLANCEASY_ENABLE_JIT=1", "-DKHRONOS_STATIC",
            "-Ideps/glanceasy/include", "-Ideps/glanceasy", "-Ideps/glanceasy/src",
            "-Ideps/glanceasy/src/glsl", "-Ideps/glanceasy/deps/sljit/sljit_src")
if ($NoSimd) { $target += "-DGLANCEASY_NO_SIMD=1" }

$sources = @(
  "src/glanceasy_context.cpp", "src/glanceasy_raster.cpp", "src/glanceasy_texture.cpp",
  "src/glanceasy_texture_compressed.cpp", "src/glanceasy_draw.cpp",
  "src/glanceasy_fastmath.cpp", "src/glanceasy_simd.cpp",
  "src/glanceasy_api_common.cpp", "src/glanceasy_api_state.cpp",
  "src/glanceasy_api_buffer.cpp", "src/glanceasy_api_texture.cpp",
  "src/glanceasy_api_texture3d.cpp", "src/glanceasy_api_framebuffer.cpp",
  "src/glanceasy_api_program.cpp", "src/glanceasy_api_draw.cpp",
  "src/glanceasy_api_stubs.cpp",
  "src/glsl/glsl_types.cpp", "src/glsl/glsl_lexer.cpp", "src/glsl/glsl_parser.cpp",
  "src/glsl/glsl_program.cpp", "src/glsl/glsl_eval.cpp", "src/glsl/glsl_jit.cpp"
)

$objects = @()
$failed = $false
foreach ($src in $sources) {
  $obj = Join-Path $OutDir ((($src -replace "[/\\]", "_") -replace "\.cpp$", ".o") -replace "^", $(if ($NoSimd) { "nosimd_" } else { "" }))
  $objects += $obj
  if ((Test-Path $obj) -and ((Get-Item $obj).LastWriteTime -gt (Get-Item (Join-Path "deps/glanceasy" $src)).LastWriteTime)) { continue }
  & $Zig c++ @target -std=c++17 -c (Join-Path "deps/glanceasy" $src) -o $obj 2>&1 |
    Select-String -Pattern 'error|warning: .*NEON|undefined' | Select-Object -First 6
  if ($LASTEXITCODE -ne 0) { Write-Host "FAILED $src"; $failed = $true }
}

$sljitObj = Join-Path $OutDir "sljitLir.o"
& $Zig cc @target -std=c99 -w -c "deps/glanceasy/deps/sljit/sljit_src/sljitLir.c" -o $sljitObj 2>&1 |
  Select-String -Pattern 'error' | Select-Object -First 6
if ($LASTEXITCODE -ne 0) { Write-Host "FAILED sljit"; $failed = $true }

$benchObj = Join-Path $OutDir "arm_bench.o"
& $Zig c++ @target -std=c++17 -c "tools/arm_bench/arm_bench.cpp" -o $benchObj 2>&1 |
  Select-String -Pattern 'error' | Select-Object -First 6
if ($LASTEXITCODE -ne 0) { Write-Host "FAILED arm_bench.cpp"; $failed = $true }

if ($failed) { Write-Host "ARM build failed"; exit 1 }

$exe = Join-Path $OutDir ($(if ($NoSimd) { "arm_bench_nosimd" } else { "arm_bench" }))
& $Zig c++ @target -static $objects $sljitObj $benchObj -o $exe -lm 2>&1 |
  Select-String -Pattern 'error|undefined reference' | Select-Object -First 10
if ($LASTEXITCODE -ne 0) { Write-Host "ARM link failed"; exit 1 }
Write-Host "OK: $exe ($([math]::Round((Get-Item $exe).Length/1KB)) KB)"

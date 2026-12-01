# The A/B benchmark for the regular security subset extension (\d/w/\s, i, prefix prefiltration).
# Usage: pwsh-file tools\ bench_jit_regex_advanced.ps1 - Runs 5
# 正则安全子集扩展（\d/\w/\s、i、前缀预过滤）的 A/B 基准。
# 用法：pwsh -File tools\bench_jit_regex_advanced.ps1 -Runs 5
param(
    [int] $Runs = 5,
    [string] $Page = "benchmarks\jit_regex_advanced_page.html"
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$hostExe = Join-Path $root "build\webglance_embed_host.exe"
if (-not (Test-Path -LiteralPath $hostExe)) { throw "找不到 $hostExe，先构建" }
$pagePath = if ([System.IO.Path]::IsPathRooted($Page)) { $Page } else { Join-Path $root $Page }
if (-not (Test-Path -LiteralPath $pagePath)) { throw "找不到基准页 $pagePath" }

function Invoke-Case([string] $label, [bool] $jitOn) {
    $samples = @()
    for ($i = 0; $i -lt $Runs; $i++) {
        Remove-Item Env:WEBGLANCE_JIT -ErrorAction SilentlyContinue
        Remove-Item Env:WEBGLANCE_JIT_JS -ErrorAction SilentlyContinue
        if (-not $jitOn) { $env:WEBGLANCE_JIT = "0" }
        else { $env:WEBGLANCE_JIT_JS = "0" }

        $out = & $hostExe --selftest $pagePath 2>&1
        $text = ($out | Out-String)
        $m = [regex]::Match($text, 'title=regex-advanced-ms=(\d+)\|scan-ms=(\d+)\|class-ms=(\d+)\|i-ms=(\d+)\|total-ms=(\d+)\|n=(\d+)\|m=(\d+)\|k=(\d+)\|len=(\d+)')
        if (-not $m.Success) { throw "基准页没有返回预期标题：`n$text" }
        $samples += [pscustomobject]@{
            Total = [int]$m.Groups[1].Value
            Scan  = [int]$m.Groups[2].Value
            Class = [int]$m.Groups[3].Value
            IgnoreCase = [int]$m.Groups[4].Value
            N = $m.Groups[6].Value
            M = $m.Groups[7].Value
            K = $m.Groups[8].Value
            Len = $m.Groups[9].Value
        }
    }
    Remove-Item Env:WEBGLANCE_JIT -ErrorAction SilentlyContinue
    Remove-Item Env:WEBGLANCE_JIT_JS -ErrorAction SilentlyContinue

    function Median($values) {
        $sorted = @($values | Sort-Object)
        return $sorted[[int]($sorted.Count / 2)]
    }
    [pscustomobject]@{
        Mode = $label
        Total = Median ($samples | ForEach-Object Total)
        Scan = Median ($samples | ForEach-Object Scan)
        Class = Median ($samples | ForEach-Object Class)
        IgnoreCase = Median ($samples | ForEach-Object IgnoreCase)
        N = $samples[0].N; M = $samples[0].M; K = $samples[0].K; Len = $samples[0].Len
    }
}

$off = Invoke-Case "JIT=0" $false
$on  = Invoke-Case "JIT=1（默认）" $true
$off | Format-Table -AutoSize
$on  | Format-Table -AutoSize
Write-Output ("scan   {0} → {1} ms，约 {2}x" -f $off.Scan, $on.Scan, [math]::Round($off.Scan / [math]::Max(1,$on.Scan), 2))
Write-Output ("class  {0} → {1} ms，约 {2}x" -f $off.Class, $on.Class, [math]::Round($off.Class / [math]::Max(1,$on.Class), 2))
Write-Output ("i      {0} → {1} ms，约 {2}x" -f $off.IgnoreCase, $on.IgnoreCase, [math]::Round($off.IgnoreCase / [math]::Max(1,$on.IgnoreCase), 2))
Write-Output ("校验 n={0} m={1} k={2} len={3}" -f $on.N, $on.M, $on.K, $on.Len)

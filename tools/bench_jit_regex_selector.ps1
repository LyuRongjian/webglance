# Regular / Selector JIT A/B: same page, same binary.
# WEBGLANCE_JIT_JS = 0 on both sides, avoiding JS value JIT interference; and WEBGLANCE_JIT = 0 on the off side.
# Usage: pwsh-file tools\ bench_jit_regex_selector.ps1 - Runs 5
# 正则 / 选择器 JIT 分别 A/B：同一页面、同一二进制。
# 两侧都设 WEBGLANCE_JIT_JS=0，避免 JS 数值 JIT 干扰；off 侧再加 WEBGLANCE_JIT=0。
# 用法：pwsh -File tools\bench_jit_regex_selector.ps1 -Runs 5
param(
    [int] $Runs = 5,
    [string] $Page = "benchmarks\jit_regex_selector_page.html"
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
        $env:WEBGLANCE_JIT_JS = "0"
        if ($jitOn) { Remove-Item Env:WEBGLANCE_JIT -ErrorAction SilentlyContinue }
        else { $env:WEBGLANCE_JIT = "0" }

        $out = & $hostExe --selftest $pagePath 2>&1
        $text = ($out | Out-String)
        $m = [regex]::Match($text, 'title=regex-ms=(\d+)\|selector-ms=(\d+)\|total-ms=(\d+)\|n=(\d+)\|m=(\d+)')
        if (-not $m.Success) { throw "基准页没有返回预期标题：`n$text" }
        $samples += [pscustomobject]@{
            RegexMs    = [int]$m.Groups[1].Value
            SelectorMs = [int]$m.Groups[2].Value
            TotalMs    = [int]$m.Groups[3].Value
            N          = $m.Groups[4].Value
            M          = $m.Groups[5].Value
        }
    }
    Remove-Item Env:WEBGLANCE_JIT -ErrorAction SilentlyContinue
    Remove-Item Env:WEBGLANCE_JIT_JS -ErrorAction SilentlyContinue

    $regex = @($samples | ForEach-Object RegexMs | Sort-Object)
    $selector = @($samples | ForEach-Object SelectorMs | Sort-Object)
    $total = @($samples | ForEach-Object TotalMs | Sort-Object)
    [pscustomobject]@{
        Mode         = $label
        RegexMs      = $regex[[int]($regex.Count / 2)]
        SelectorMs   = $selector[[int]($selector.Count / 2)]
        TotalMs      = $total[[int]($total.Count / 2)]
        RegexSamples = ($regex -join "/")
        SelSamples   = ($selector -join "/")
        N            = $samples[0].N
        M            = $samples[0].M
    }
}

$off = Invoke-Case "JIT=0" $false
$on  = Invoke-Case "JIT=1（默认）" $true

$off | Format-Table -AutoSize
$on  | Format-Table -AutoSize
Write-Output ("正则中位数：{0} ms → {1} ms，约 {2}x" -f $off.RegexMs, $on.RegexMs,
    [math]::Round($off.RegexMs / [math]::Max(1, $on.RegexMs), 2))
Write-Output ("选择器中位数：{0} ms → {1} ms，约 {2}x" -f $off.SelectorMs, $on.SelectorMs,
    [math]::Round($off.SelectorMs / [math]::Max(1, $on.SelectorMs), 2))
Write-Output ("校验值 n={0}，m={1}" -f $on.N, $on.M)

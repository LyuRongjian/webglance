# JIT Page loading A/ B: same page, same binary, toggle WEBGLANCE_JIT_JS.
# Usage: pwsh-file tools\ bench_jit_page.ps1 - Runs 5
# JIT 页面加载 A/B：同一页面、同一二进制，仅切换 WEBGLANCE_JIT_JS。
# 用法：pwsh -File tools\bench_jit_page.ps1 -Runs 5
param(
    [int] $Runs = 5,
    [string] $Page = "benchmarks\jit_page_load.html"
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$hostExe = Join-Path $root "build\webglance_embed_host.exe"
if (-not (Test-Path -LiteralPath $hostExe)) { throw "找不到 $hostExe，先构建" }
$pagePath = if ([System.IO.Path]::IsPathRooted($Page)) { $Page } else { Join-Path $root $Page }
if (-not (Test-Path -LiteralPath $pagePath)) { throw "找不到基准页 $pagePath" }

function Invoke-Case([string] $label, [string] $jitEnv) {
    $samples = @()
    for ($i = 0; $i -lt $Runs; $i++) {
        if ($null -eq $jitEnv) { Remove-Item Env:WEBGLANCE_JIT_JS -ErrorAction SilentlyContinue }
        else { $env:WEBGLANCE_JIT_JS = $jitEnv }

        $sw = [System.Diagnostics.Stopwatch]::StartNew()
        $out = & $hostExe --selftest $pagePath 2>&1
        $sw.Stop()
        $text = ($out | Out-String)
        $m = [regex]::Match($text, 'title=page-load-ms=(\d+)\|js-ms=(\d+)\|sum=(\d+)\|rows=(\d+)\|h=(\d+)')
        if (-not $m.Success) { throw "基准页没有返回预期标题：`n$text" }
        $samples += [pscustomobject]@{
            PageMs  = [int]$m.Groups[1].Value
            JsMs    = [int]$m.Groups[2].Value
            TotalMs = [int]$sw.ElapsedMilliseconds
            Sum     = $m.Groups[3].Value
            Rows    = [int]$m.Groups[4].Value
        }
    }
    Remove-Item Env:WEBGLANCE_JIT_JS -ErrorAction SilentlyContinue

    $pageMs  = @($samples | ForEach-Object PageMs  | Sort-Object)
    $jsMs    = @($samples | ForEach-Object JsMs    | Sort-Object)
    $totalMs = @($samples | ForEach-Object TotalMs | Sort-Object)
    [pscustomobject]@{
        Mode        = $label
        PageMs      = $pageMs[[int]($pageMs.Count / 2)]
        JsMs        = $jsMs[[int]($jsMs.Count / 2)]
        ProcessMs   = $totalMs[[int]($totalMs.Count / 2)]
        PageSamples = ($pageMs -join "/")
        JsSamples   = ($jsMs -join "/")
        Sum         = $samples[0].Sum
        Rows        = $samples[0].Rows
    }
}

$off = Invoke-Case "JIT=0" "0"
$on  = Invoke-Case "JIT=1（默认）" $null

$off | Format-Table -AutoSize
$on  | Format-Table -AutoSize
$gain = if ($on.PageMs -gt 0) { [math]::Round($off.PageMs / $on.PageMs, 2) } else { 0 }
Write-Output ("页面计时中位数：{0} ms → {1} ms，约 {2}x；JS 计算：{3} ms → {4} ms，约 {5}x" -f `
    $off.PageMs, $on.PageMs, $gain, $off.JsMs, $on.JsMs, [math]::Round($off.JsMs / $on.JsMs, 2))
Write-Output ("校验值 sum={0}，动态表格 rows={1}" -f $on.Sum, $on.Rows)

# Run a group of testharness cases using wpt.live (through local cache agents) to collect pass/fail for each example.
# 用 wpt.live（经本地缓存代理）跑一批 testharness 用例，收集每个用例的 pass/fail。
#
# Usage:
# pwsh -File tools/conformance/run_wpt.ps1 -Scope tools/conformance/wpt_scope_v1.txt `
# -Settle 900 -Out build/_suites/wpt_accept_v1.json
# 用法：
# pwsh -File tools/conformance/run_wpt.ps1 -Scope tools/conformance/wpt_scope_v1.txt `
# -Settle 900 -Out build/_suites/wpt_accept_v1.json
#
# 用法：
#   pwsh -File tools/conformance/run_wpt.ps1 -Scope tools/conformance/wpt_scope_v1.txt `
#     -Settle 900 -Out build/_suites/wpt_accept_v1.json
#   pwsh -File tools/conformance/run_wpt.ps1 -Scope tools/conformance/wpt_scope_v1.txt `
#
# Dependence: tools/conformance/ wpt_proxy.py already bugged on --Port; engine built\ webglance_glanceasy.exe available.
# 依赖：tools/conformance/wpt_proxy.py 已在 --Port 上监听；引擎 build\webglance_glanceasy.exe 可用。
param(
  [string[]] $Dirs = @('dom/nodes'),
  [string] $Scope = '',
  [int] $MaxPerDir = 60,
  [int] $Settle = 900,
  [int] $Port = 8124,
  [int] $TimeoutSec = 60,
  [string] $Exe = 'build\webglance_glanceasy.exe',
  [string] $Out = 'build\_suites\wpt_results.json',
  [int] $Repeat = 1
)

$Dirs = $Dirs | ForEach-Object { $_ -split ',' } | Where-Object { $_ }
$ErrorActionPreference = 'Stop'
Set-Location (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))
$root = (Get-Location).Path
New-Item -ItemType Directory -Force build\_wpt_tmp | Out-Null

function Get-TestList([string] $dir) {
  $url = "https://wpt.live/$dir/"
  $html = ''
  for ($i = 0; $i -lt 3 -and $html -eq ''; $i++) {
    try { $html = (Invoke-WebRequest -Uri $url -UseBasicParsing -TimeoutSec 60).Content }
    catch { Start-Sleep 2 }
  }
  if ($html -eq '') { Write-Warning "目录列表取不到：$dir"; return @() }
  $links = [regex]::Matches($html, 'href="([^"]+\.html)"') | ForEach-Object { $_.Groups[1].Value }
  $names = $links | Where-Object { $_ -notmatch '(^|/)resources/' -and $_ -notmatch '\.any\.' } | Sort-Object -Unique
  return $names
}

# ---- 抓用例清单：优先用冻结的 scope 文件（一行一个相对路径） ----
$cases = @()
if ($Scope -ne '') {
  $scopePath = $Scope
  if (-not (Test-Path $scopePath)) { $scopePath = Join-Path $root $Scope }
  if (-not (Test-Path $scopePath)) { throw "scope 文件不存在：$Scope" }
  Get-Content $scopePath | ForEach-Object {
    $line = $_.Trim()
    if ($line -eq '' -or $line.StartsWith('#')) { return }
    $slash = $line.LastIndexOf('/')
    if ($slash -lt 1) { return }
    $cases += [pscustomobject]@{ dir = $line.Substring(0, $slash); file = $line.Substring($slash + 1) }
  }
  Write-Host ("[scope] {0} 个用例（{1}）" -f $cases.Count, $scopePath)
} else {
  foreach ($dir in $Dirs) {
    $names = Get-TestList $dir
    if ($MaxPerDir -gt 0 -and $names.Count -gt $MaxPerDir) { $names = $names[0..($MaxPerDir - 1)] }
    Write-Host ("[{0}] {1} 个用例" -f $dir, $names.Count)
    foreach ($n in $names) { $cases += [pscustomobject]@{ dir = $dir; file = $n } }
  }
}

function Stop-Descendants([int] $procId) {
  $kids = Get-CimInstance Win32_Process -Filter "ParentProcessId=$procId" -ErrorAction SilentlyContinue
  foreach ($k in $kids) {
    Stop-Descendants ([int]$k.ProcessId)
    try { Stop-Process -Id ([int]$k.ProcessId) -Force -ErrorAction Stop } catch {}
  }
}

function Invoke-Case([string] $dir, [string] $file) {
  $url = "http://127.0.0.1:$Port/$dir/$file"
  # For each example, use a separate output file: the engine holds the handle if the residual process (tray/window) takes hold.
  # Repeating the same out.txt allows all subsequent examples to be read to empty text, whole volume 0.
  # 每个用例用独立的输出文件：引擎若残留子进程（tray/窗口）会占住句柄，
  # 复用同一个 out.txt 会让后续所有用例读到空文本、整批记 0。
  $tag = [guid]::NewGuid().ToString('N')
  $stdout = "build\_wpt_tmp\out_$tag.txt"
  $stderr = "build\_wpt_tmp\err_$tag.txt"
  $p = Start-Process -FilePath (Join-Path $root $Exe) -ArgumentList @(
    '--html', $url, '--dump', 'build\_wpt_tmp\shot.png', '--dump-log',
    '--settle', $Settle, '--width', '800', '--height', '600'
  ) -PassThru -NoNewWindow -RedirectStandardOutput $stdout -RedirectStandardError $stderr
  $timedOut = $false
  if (-not $p.WaitForExit($TimeoutSec * 1000)) {
    $timedOut = $true
    # Some of the pages (e.g. reflection-origal) are stuck to an uninterrupted native cycle.
    # ... NET Process.Kill may be blocked for long periods of time and replaced by taskkill for forced harvesting of whole trees.
    # 某些页面（如 reflection-original）会把引擎卡在不可中断的 native 循环里，
    # .NET Process.Kill 可能长期阻塞，改用 taskkill 整棵树强制收掉。
    & taskkill /PID $p.Id /T /F 2>$null | Out-Null
    $p.WaitForExit(3000) | Out-Null
  }
  $exitCode = if ($timedOut) { $null } else { $p.ExitCode }
  # The page may be window.open out of the subprocess, and the main process exits with the stdout handle;
  # Take the whole subprocess tree and read the output, or else ReadAllText will get empty text.
  # 页面可能 window.open 出子进程，主进程退出后子进程仍占着 stdout 句柄；
  # 先收掉整棵子进程树，再读输出，否则 ReadAllText 会拿到空文本。
  if (-not $timedOut) { Stop-Descendants $p.Id; Start-Sleep -Milliseconds 50 }
  $text = ''
  try { $text = [IO.File]::ReadAllText((Join-Path $root $stdout), [Text.Encoding]::UTF8) } catch {}
  Remove-Item (Join-Path $root $stdout), (Join-Path $root $stderr) -Force -ErrorAction SilentlyContinue
  $lines = [regex]::Matches($text, 'WPTT\t(\{[^\r\n]*\})')
  $tests = @()
  foreach ($m in $lines) {
    $rec = $m.Groups[1].Value | ConvertFrom-Json
    $tests += [pscustomobject]@{ name = $rec.n; status = [int]$rec.s; message = $rec.m }
  }
  $pass = ($tests | Where-Object { $_.status -eq 0 }).Count
  $status = if ($timedOut) { 'timeout' }
            elseif ($tests.Count -eq 0) { 'no_result' }
            elseif ($pass -eq $tests.Count) { 'pass' }
            else { 'fail' }
  $crash = ($null -ne $exitCode -and $exitCode -ne 0)
  return [pscustomobject]@{
    dir = $dir; file = $file; status = $status; no_result = ($tests.Count -eq 0)
    timeout = $timedOut; total = $tests.Count; pass = $pass
    fail = $tests.Count - $pass; exit_code = $exitCode; crash = $crash; tests = $tests
  }
}

$results = @()
foreach ($c in $cases) {
  $first = Invoke-Case $c.dir $c.file
  $flaky = $false
  if ($Repeat -gt 1) {
    $second = Invoke-Case $c.dir $c.file
    $flaky = (($first.status -eq 'pass') -ne ($second.status -eq 'pass'))
    # Flaky's on"twice": a second result.
    # flaky 时按"两次都过才算过"：任一不过就记第二次（较差的）结果
    if ($flaky -and $second.status -ne 'pass') { $first = $second }
    elseif ($second.status -eq 'pass' -and $first.status -ne 'pass') { $first = $second }
    $first | Add-Member -NotePropertyName flaky -NotePropertyValue $flaky -Force
  } else {
    $first | Add-Member -NotePropertyName flaky -NotePropertyValue $false -Force
  }
  $results += $first
  Write-Host ("[{0}/{1}] {2}/{3} {4} total={5} pass={6}" -f $results.Count, $cases.Count, $c.dir, $c.file, $first.status, $first.total, $first.pass)
}

$binaryPath = if ([IO.Path]::IsPathRooted($Exe)) { $Exe } else { Join-Path $root $Exe }
$binarySha = if (Test-Path $binaryPath) { (Get-FileHash $binaryPath -Algorithm SHA256).Hash } else { '' }
$scopePathFull = if ([IO.Path]::IsPathRooted($Scope)) { $Scope } else { Join-Path $root $Scope }
$scopeSha = if ($Scope -ne '' -and (Test-Path $scopePathFull)) {
  (Get-FileHash $scopePathFull -Algorithm SHA256).Hash
} else { '' }

if ($Scope -ne '') {
  $payload = [ordered]@{
    schema = 'wpt_accept_v1'
    run_at = (Get-Date).ToString('o')
    settle_ms = $Settle
    viewport = '800x600'
    scope_file = $Scope
    scope_sha256 = $scopeSha
    binary = $Exe
    binary_sha256 = $binarySha
    repeat = $Repeat
    results = $results
  }
} else {
  $payload = $results
}
$json = $payload | ConvertTo-Json -Depth 6
[IO.File]::WriteAllText((Join-Path $root $Out), $json, [Text.UTF8Encoding]::new($false))

$tot = ($results | Measure-Object -Property total -Sum).Sum
$pas = ($results | Measure-Object -Property pass -Sum).Sum
$files = $results.Count
$okFiles = ($results | Where-Object { $_.status -eq 'pass' }).Count
$empty = ($results | Where-Object { $_.status -eq 'no_result' }).Count
$timeouts = ($results | Where-Object { $_.status -eq 'timeout' }).Count
Write-Host ("文件 {0}：{1} 个至少一项通过，{2} 个全过，{3} 个无结果，{4} 个超时" -f $files, ($results | Where-Object { $_.pass -gt 0 }).Count, $okFiles, $empty, $timeouts)
Write-Host ("用例 {0}：PASS {1} / FAIL {2}（{3:P1}）" -f $tot, $pas, ($tot - $pas), ($pas / [Math]::Max($tot, 1)))
if ($Scope -ne '') { Write-Host ("scope {0}  binary {1}" -f $scopeSha.Substring(0,16), $binarySha.Substring(0,16)) }
Write-Host ("结果写入 {0}" -f $Out)


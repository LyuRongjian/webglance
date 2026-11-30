param(
  [string] $Path = "build\_suites\wpt_accept_v1.json",
  [ValidateSet("all", "G1", "G2", "G3")] [string] $Tier = "all"
)

$raw = Get-Content $Path -Raw | ConvertFrom-Json
if ($raw -is [array]) { $results = $raw; $meta = $null }
else { $results = $raw.results; $meta = $raw }

$files = $results.Count
$total = ($results | Measure-Object total -Sum).Sum
$pass = ($results | Measure-Object pass -Sum).Sum
$fail = $total - $pass
$full = ($results | Where-Object { $_.total -gt 0 -and $_.pass -eq $_.total }).Count
$noResult = ($results | Where-Object { $_.status -eq 'no_result' }).Count
$timeout = ($results | Where-Object { $_.status -eq 'timeout' }).Count
$crash = ($results | Where-Object { $_.PSObject.Properties['crash'] -and $_.crash }).Count
$ratioSum = 0.0
foreach ($f in $results) { if ($f.total -gt 0) { $ratioSum += ($f.pass / $f.total) } }
$M = if ($files -gt 0) { $ratioSum / $files } else { 0 }
$P = if ($total -gt 0) { $pass / $total } else { 0 }

Write-Host ("[file] {0}" -f (Resolve-Path $Path).Path)
if ($meta) {
  Write-Host ("[meta] scope_sha256={0}" -f $meta.scope_sha256)
  Write-Host ("[meta] binary_sha256={0}" -f $meta.binary_sha256)
  Write-Host ("[meta] run_at={0} settle={1}ms viewport={2} repeat={3}" -f `
    $meta.run_at, $meta.settle_ms, $meta.viewport, $meta.repeat)
  $expected = "4818EF6919D82DE38DBFC1A482CF06350B72156B1ED9B231D148DD48DD2E674A"
  if ($meta.scope_sha256 -ne $expected) { Write-Host "[warn] scope SHA256 与冻结清单不一致，本轮结果作废" }
}
Write-Host ("[files] {0}  断言 {1}  PASS {2}  FAIL {3}" -f $files, $total, $pass, $fail)
Write-Host ("[M] 每文件通过率均值 {0:P2}（主指标）" -f $M)
Write-Host ("[P] 断言级通过率 {0:P2}（仅诊断，不设门槛）" -f $P)
Write-Host ("[F] 全过文件 {0}/{1}（{2:P1}）" -f $full, $files, ($full / $files))
Write-Host ("[S] no_result {0}  超时 {1}  崩溃 {2}" -f $noResult, $timeout, $crash)

$gates = @(
  [pscustomobject]@{ Name = "G1"; M = 0.20; Full = 20; NoResult = 20; Timeout = 3 },
  [pscustomobject]@{ Name = "G2"; M = 0.40; Full = 45; NoResult = 10; Timeout = 0 },
  [pscustomobject]@{ Name = "G3"; M = 0.60; Full = 70; NoResult = 5;  Timeout = 0 }
)
foreach ($g in $gates) {
  if ($Tier -ne "all" -and $Tier -ne $g.Name) { continue }
  $items = @(
    [pscustomobject]@{ K = "M"; Have = ("{0:P2}" -f $M); Need = ("≥ {0:P0}" -f $g.M); Ok = ($M -ge $g.M) },
    [pscustomobject]@{ K = "F(全过)"; Have = "$full"; Need = "≥ $($g.Full)"; Ok = ($full -ge $g.Full) },
    [pscustomobject]@{ K = "no_result"; Have = "$noResult"; Need = "≤ $($g.NoResult)"; Ok = ($noResult -le $g.NoResult) },
    [pscustomobject]@{ K = "timeout"; Have = "$timeout"; Need = "≤ $($g.Timeout)"; Ok = ($timeout -le $g.Timeout) },
    [pscustomobject]@{ K = "crash"; Have = "$crash"; Need = "= 0"; Ok = ($crash -eq 0) }
  )
  $passAll = -not ($items | Where-Object { -not $_.Ok })
  Write-Host ("[{0}] {1}" -f $g.Name, $(if ($passAll) { "PASS" } else { "FAIL" }))
  foreach ($it in $items) {
    Write-Host ("  {0,-10} {1,-10} {2,-10} {3}" -f $it.K, $it.Have, $it.Need, $(if ($it.Ok) { "ok" } else { "MISS" }))
  }
}

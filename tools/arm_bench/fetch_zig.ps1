param(
  [string]$Dir = "C:\Users\LyuRongjian\Tools\zigparts",
  [string]$Url = "https://ziglang.org/download/0.17.1/zig-x86_64-windows-0.17.1.zip",
  [long]$Total = 100343666,
  [int]$Block = 300000,
  [int]$Parallel = 16
)
$ErrorActionPreference = "Continue"
$blocks = [math]::Ceiling($Total / $Block)
while ($true) {
  $missing = @()
  for ($i = 0; $i -lt $blocks; $i++) {
    $start = $i * $Block
    $end = [math]::Min($Total - 1, $start + $Block - 1)
    $expect = $end - $start + 1
    $path = Join-Path $Dir ("b{0:d4}.bin" -f $i)
    if (-not (Test-Path $path) -or (Get-Item $path).Length -lt $expect) { $missing += $i }
  }
  if ($missing.Count -eq 0) { Write-Host "all blocks complete"; break }
  for ($w = 0; $w -lt $missing.Count; $w += $Parallel) {
    $jobs = @()
    for ($k = 0; $k -lt $Parallel -and ($w + $k) -lt $missing.Count; $k++) {
      $i = $missing[$w + $k]
      $start = $i * $Block
      $end = [math]::Min($Total - 1, $start + $Block - 1)
      $path = Join-Path $Dir ("b{0:d4}.bin" -f $i)
      $jobs += Start-Process -FilePath curl.exe -ArgumentList @(
        "-s", "-L", "--max-time", "40", "-r", "$start-$end", "-o", $path, $Url) -NoNewWindow -PassThru
    }
    $jobs | Wait-Process
  }
  Write-Host ("pass done: missing was " + $missing.Count)
}

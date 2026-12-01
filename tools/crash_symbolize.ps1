# Stage 27: symbolize crash offsets into function names
# 阶段27：把崩溃报告里的 webglance.exe+0x 偏移翻成函数名
#
# Why it is needed: product exe without symbol table, addr2line cannot ask anything.
# But each build will leave a link-period symbol list -- each symbol has a link address,
# The size, and from which.obj. This script is to take the Map as the symbol server:
# 为什么需要它：产品 exe 不带符号表（Release + 剥离），addr2line 是问不出东西的。
# 但每次构建都会留一张链接期符号表 build\webglance.map——里面有每个符号的链接地址、
# 大小、以及它来自哪个 .obj（也就知道是哪个 .cpp）。这个脚本就是拿 map 当"符号服务器"：
#
# 1. 从报告里读「主模块基址」，把 `+0x偏移` 还原成链接期地址；
# 2. Find a room in the Map to cover that symbol;
# 3. Returning the name Mangled to adult language with c++filt.
# 1. 从报告里读「主模块基址」，把 `+0x偏移` 还原成链接期地址；
# 2. 在 map 里找区间 `[地址, 地址+大小)` 覆盖它的那个符号；
# 3. 用 c++filt 把 mangled 名字还原成人话。
#
# 用法：
#   .\tools\crash_symbolize.ps1 -Report "$env:LOCALAPPDATA\webglance\crash\crash-20261117-130538-22848.txt"
#   .\tools\crash_symbolize.ps1 -Report ... -Map D:\old-build\webglance.map   # 换一次构建的 map
#
# Read only, don't change the report, don't touch exe.
# 只读，不改报告，不碰 exe。

param(
    [Parameter(Mandatory = $true)][string]$Report,
    [string]$Map = "",
    [string]$Exe = ""
)

$ErrorActionPreference = 'Stop'

if (-not (Test-Path -LiteralPath $Report)) { Write-Error "找不到报告：$Report"; exit 1 }
if (-not $Map) { $Map = Join-Path (Split-Path $PSScriptRoot -Parent) "build\webglance.map" }
if (-not $Exe) { $Exe = Join-Path (Split-Path $PSScriptRoot -Parent) "build\webglance.exe" }
if (-not (Test-Path -LiteralPath $Map)) {
    Write-Error "找不到 $Map`n这张 map 是构建时生成的；换机器或清过 build\ 目录就没了，只能拿到符号名以外的信息。"
    exit 1
}

$reportText = [IO.File]::ReadAllText($Report)

$base = 0
$m = [regex]::Match($reportText, '主模块基址: 0x([0-9A-Fa-f]+)')
if ($m.Success) { $base = [Convert]::ToUInt64($m.Groups[1].Value, 16) }
if ($base -eq 0) {
    Write-Host "报告里没有「主模块基址」一行（旧版报告？），按 MinGW x64 默认 0x140000000 处理" -ForegroundColor Yellow
    $base = [Convert]::ToUInt64("140000000", 16)
}

Write-Host ("报告: {0}" -f (Split-Path $Report -Leaf))
Write-Host ("map : {0}" -f $Map)
Write-Host ("基址: 0x{0:X}" -f $base)
Write-Host ""

# ---- 解析 map：内存布局段的每一节是"名字一行 + 地址/大小/来源一行" ----
$entries = New-Object 'System.Collections.Generic.List[object]'
$pendingName = $null
$lineNo = 0

foreach ($line in [IO.File]::ReadLines($Map)) {
    $lineNo++
    if ($line -match '^\s+\.?([^\s].*)$' -and $line -notmatch '0x[0-9a-fA-F]{8}') {
        # Like".text$ ZL12crash_filterP19_EXCEPTION_POINTERS"
        # 形如 " .text$_ZL12crash_filterP19_EXCEPTION_POINTERS"
        $pendingName = $line.Trim()
        continue
    }
    if ($line -match '^\s+0x([0-9a-fA-F]{8,16})\s+0x([0-9a-fA-F]+)\s*(.*)$') {
        $addr = [Convert]::ToUInt64($matches[1], 16)
        $size = [Convert]::ToUInt64($matches[2], 16)
        $src  = $matches[3].Trim()
        if ($null -ne $pendingName -and $size -gt 0) {
            $name = $pendingName
            if ($name.StartsWith('.')) { $name = $name.Substring(1) }
            # .text$ <mangled> /.data$ <mangled> : remove prefix and leave only symbols
            # .text$<mangled> / .data$<mangled>：去掉节前缀，只留符号
            $dollar = $name.IndexOf('$')
            if ($dollar -ge 0) { $name = $name.Substring($dollar + 1) }
            $entries.Add([pscustomobject]@{ Addr = $addr; Size = $size; Name = $name; Src = $src })
        }
        $pendingName = $null
    }
}
Write-Host ("map 条目: {0}" -f $entries.Count)

# Map addresses are ** link period VA ** (with PE) and in report RVA
# (run base address + RVA = running time address). So"Link period address = ImageBase + RVA."
# ImageBase Direct reading of exe ' s PE head is the most accurate -- alignment with the minimum symbol address is offset by the absolute symbol.
# map 里的地址是**链接期 VA**（含 PE 的 ImageBase），报告里给的是 RVA
# （运行基址 + RVA = 运行时地址）。所以「链接期地址 = ImageBase + RVA」。
# ImageBase 直接读 exe 的 PE 头最准——用最小符号地址下取整会被绝对符号带偏。
$imageBase = [UInt64]0
if (Test-Path -LiteralPath $Exe) {
    $fs = [IO.File]::OpenRead($Exe)
    try {
        $br = New-Object byte[] 0x40
        [void]$fs.Read($br, 0, 0x40)
        $lfanew = [BitConverter]::ToUInt32($br, 0x3C)
        $fs.Position = $lfanew + 0x30           # OptionalHeader 里的 ImageBase（PE32+ 在 0x18）
        $ib = New-Object byte[] 8
        [void]$fs.Read($ib, 0, 8)
        $imageBase = [BitConverter]::ToUInt64($ib, 0)
    } finally { $fs.Dispose() }
}
if ($imageBase -eq 0) { $imageBase = [UInt64]0x140000000 }
$linkBase = $imageBase
Write-Host ("链接基址: 0x{0:X}（运行基址 0x{1:X}）" -f $linkBase, $base)

# Address Query: Sort by address and find the last ddr < = target in half, then see if it covers
# 地址查询：先按地址排序，二分找最后一个 addr <= 目标，再看它是否覆盖
$sorted = $entries | Sort-Object Addr
$addrs  = New-Object 'System.Collections.Generic.List[UInt64]'
foreach ($e in $sorted) { $addrs.Add($e.Addr) }

function Find-Symbol([UInt64]$vma) {
    $lo = 0; $hi = $addrs.Count - 1; $best = -1
    while ($lo -le $hi) {
        $mid = [int](($lo + $hi) / 2)
        if ($addrs[$mid] -le $vma) { $best = $mid; $lo = $mid + 1 } else { $hi = $mid - 1 }
    }
    if ($best -lt 0) { return $null }
    # Backwards: Map may have multiple addresses (alias/ header) to cover the smallest
    # 往回退几格：map 里同一地址可能有多条（别名 / 节头），取覆盖且大小最小的
    $cand = $null
    for ($i = $best; $i -ge 0 -and $i -ge $best - 8; $i--) {
        $e = $sorted[$i]
        if ($e.Addr -le $vma -and $vma -lt ($e.Addr + $e.Size)) {
            if ($null -eq $cand -or $e.Size -lt $cand.Size) { $cand = $e }
        }
    }
    return $cand
}

# Use the c++filt bundled with MinGW
# c++filt：MinGW 自带的那个
$cxxfilt = Join-Path (Split-Path $PSScriptRoot -Parent) "codeblocks-25.03mingw-nosetup\MinGW\bin\c++filt.exe"
if (-not (Test-Path -LiteralPath $cxxfilt)) { $cxxfilt = $null }
function Demangle([string]$n) {
    if (-not $cxxfilt -or -not $n) { return $n }
    $out = & $cxxfilt $n 2>$null
    if ($out) { return ($out -join ' ').Trim() }
    return $n
}

# ---- 遍历报告里的 webglance.exe 帧 ----
$frameRe = [regex]'(#\d{2})\s+0x([0-9A-Fa-f]{16})\s+webglance\.exe\+0x([0-9A-Fa-f]+)'
$hits = 0
foreach ($line in ($reportText -split "`r?`n")) {
    $fm = $frameRe.Match($line)
    if ($fm.Success) {
        $vma = $linkBase + [Convert]::ToUInt64($fm.Groups[3].Value, 16)
        $sym = Find-Symbol $vma
        if ($sym) {
            $name = Demangle $sym.Name
            $src  = $sym.Src
            if ($src -match 'CMakeFiles/webglance\.dir/(.+\.obj)') { $src = $matches[1] -replace '\.obj$', '' }
            Write-Host ("{0}  +0x{1,-8} → {2}" -f $fm.Groups[1].Value, $fm.Groups[3].Value, $name)
            if ($src) { Write-Host ("          来源: {0}" -f $src) -ForegroundColor DarkGray }
        } else {
            Write-Host ("{0}  +0x{1,-8} → （map 里没有覆盖这个地址的符号：可能在 .text 尾部对齐区或被 ICF 合并）" -f $fm.Groups[1].Value, $fm.Groups[3].Value)
        }
        $hits++
    }
}

# The line on the abnormal address went through once.
# 异常地址那一行也翻一次（它常常就是崩在的那条指令）
$em = [regex]::Match($reportText, '异常地址: 0x([0-9A-Fa-f]+) \(webglance\.exe\+0x([0-9A-Fa-f]+)\)')
if ($em.Success) {
    $vma = $linkBase + [Convert]::ToUInt64($em.Groups[2].Value, 16)
    $sym = Find-Symbol $vma
    if ($sym) {
        Write-Host ""
        Write-Host ("异常地址 → {0}" -f (Demangle $sym.Name)) -ForegroundColor Cyan
    }
}

if ($hits -eq 0) { Write-Host "报告里没有 webglance.exe 的帧（可能全崩在系统 DLL 里，或者栈没展开）" -ForegroundColor Yellow }
Write-Host ""
Write-Host "提示：map 只对『同一次构建』有效；重新构建后旧报告要配旧 map。" -ForegroundColor DarkGray

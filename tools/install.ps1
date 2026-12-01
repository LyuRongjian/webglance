<#!
  webglance installer for the current user, no administrator rights required.

  Usage:
    powershell -ExecutionPolicy Bypass -File tools\install.ps1
    powershell ... -File tools\install.ps1 -DryRun
    powershell ... -File tools\install.ps1 -InstallDir "D:\Apps\webglance" -DesktopShortcut
    powershell ... -File tools\install.ps1 -InstallDir "D:\Apps\webglance" -Force

  It copies build\dist into %LOCALAPPDATA%\Programs\webglance, creates the Start Menu
  shortcut (optionally a desktop shortcut), writes an HKCU uninstall entry, and
  generates uninstall.ps1. It does not touch file associations, code signing, or
  auto-update.

  webglance 安装器（当前用户，无需管理员）
  用法：
    powershell -ExecutionPolicy Bypass -File tools\install.ps1
    powershell ... -File tools\install.ps1 -DryRun
    powershell ... -File tools\install.ps1 -InstallDir "D:\Apps\webglance" -DesktopShortcut
    powershell ... -File tools\install.ps1 -InstallDir "D:\Apps\webglance" -Force

  做的事：
    - 把 build\dist 复制到 %LOCALAPPDATA%\Programs\webglance
    - 开始菜单快捷方式（可选桌面快捷方式）
    - HKCU 卸载项（设置 → 应用 → 已安装应用里可见）
    - 生成 uninstall.ps1
  不做：文件关联（不抢默认浏览器）、签名（没有证书）、自动更新。
#>
param(
    [string] $Source = "",
    [string] $InstallDir = "$env:LOCALAPPDATA\Programs\webglance",
    [string] $RegistryKeyName = "webglance",
    [switch] $DesktopShortcut,
    [switch] $NoShortcuts,
    [switch] $NoRegistry,
    [switch] $Force,
    [switch] $DryRun
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($Source)) {
    # Run in the project: Source: built\dist; run from the portable package: source is the script directory.
    # 项目里跑：源是 build\dist；从便携包解压后跑：源就是脚本所在目录。
    if (Test-Path -LiteralPath (Join-Path $PSScriptRoot "webglance.exe") -PathType Leaf) {
        $Source = $PSScriptRoot
    } else {
        $Source = Join-Path $root "build\dist"
    }
}
if (-not [System.IO.Path]::IsPathRooted($Source)) { $Source = Join-Path $root $Source }
if (-not (Test-Path -LiteralPath $Source -PathType Container)) {
    throw "找不到安装源：$Source（先跑 tools\package.ps1）"
}
$exe = Join-Path $Source "webglance.exe"
if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) {
    throw "安装源里没有 webglance.exe：$Source"
}
if (-not (Test-Path -LiteralPath (Join-Path $Source "index.html") -PathType Leaf)) {
    throw "安装源里没有 index.html：$Source"
}

# The version is based on VERSION.txt in the package to avoid disconnection between the dead version and the exe/pack.
# 版本以包内 VERSION.txt 为准，避免安装器写死版本和 exe/包体脱节。
$displayVersion = "0.1.0"
$versionFile = Join-Path $Source "VERSION.txt"
if (Test-Path -LiteralPath $versionFile -PathType Leaf) {
    $versionText = [System.IO.File]::ReadAllText($versionFile, [System.Text.Encoding]::UTF8)
    if ($versionText -match 'webglance\s+([0-9][0-9A-Za-z.\-]*)') {
        $displayVersion = $Matches[1]
    }
}

$marker = Join-Path $InstallDir ".webglance-install"

$startMenu = Join-Path $env:APPDATA "Microsoft\Windows\Start Menu\Programs"
$link = Join-Path $startMenu "webglance.lnk"
$desktopLink = Join-Path ([Environment]::GetFolderPath("Desktop")) "webglance.lnk"
$uninstallKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\$RegistryKeyName"
$uninstallScript = Join-Path $InstallDir "uninstall.ps1"

function Show-Plan {
    "版本       : $displayVersion"
    "安装源     : $Source"
    "安装目录   : $InstallDir"
    "开始菜单   : $(if ($NoShortcuts) { '(跳过)' } else { $link })"
    "桌面快捷   : $(if ($DesktopShortcut -and -not $NoShortcuts) { $desktopLink } else { '(不创建)' })"
    "卸载注册项 : $(if ($NoRegistry) { '(跳过)' } else { $uninstallKey })"
    "卸载脚本   : $uninstallScript"
}

if ($DryRun) {
    "[dry-run] 不写任何文件/注册表"
    Show-Plan
    exit 0
}

Show-Plan
if (Test-Path -LiteralPath $InstallDir -PathType Container) {
    $existing = @(Get-ChildItem -LiteralPath $InstallDir -Force)
    if ($existing.Count -gt 0 -and -not (Test-Path -LiteralPath $marker -PathType Leaf)) {
        if (-not $Force) {
            throw "安装目录非空且没有 webglance 标记：$InstallDir。为防误删，请换目录或显式加 -Force。"
        }
    }
    # Clears only this installor ' s own directory; does not touch other user directories.
    # 只清理本安装器自己的目录；不碰用户其它目录。
    Get-ChildItem -LiteralPath $InstallDir -Force | Remove-Item -Recurse -Force
} else {
    New-Item -ItemType Directory -Path $InstallDir | Out-Null
}

Get-ChildItem -LiteralPath $Source -Force | Copy-Item -Destination $InstallDir -Recurse -Force
if (-not (Test-Path -LiteralPath (Join-Path $InstallDir "webglance.exe") -PathType Leaf)) {
    throw "复制后仍没有 webglance.exe：$InstallDir"
}
[System.IO.File]::WriteAllText($marker, "webglance $displayVersion`r`n", (New-Object System.Text.UTF8Encoding $false))

if (-not $NoShortcuts) {
    # New user configuration may not have a programms directory; CreateShortcut will not build a parent directory for us.
    # 全新用户配置可能还没有 Programs 目录；CreateShortcut 不会替我们建父目录。
    New-Item -ItemType Directory -Path $startMenu -Force | Out-Null
    $shell = New-Object -ComObject WScript.Shell
    $sc = $shell.CreateShortcut($link)
    $sc.TargetPath = Join-Path $InstallDir "webglance.exe"
    $sc.Arguments = "--html `"$(Join-Path $InstallDir 'index.html')`""
    $sc.WorkingDirectory = $InstallDir
    $sc.IconLocation = (Join-Path $InstallDir "webglance.exe") + ",0"
    $sc.Description = "webglance desktop HTML shell"
    $sc.Save()
    if ($DesktopShortcut) {
        $dc = $shell.CreateShortcut($desktopLink)
        $dc.TargetPath = $sc.TargetPath
        $dc.Arguments = $sc.Arguments
        $dc.WorkingDirectory = $InstallDir
        $dc.IconLocation = $sc.IconLocation
        $dc.Description = $sc.Description
        $dc.Save()
    }
}

if (-not $NoRegistry) {
    $estimatedBytes = (Get-ChildItem -LiteralPath $InstallDir -Recurse -File | Measure-Object -Property Length -Sum).Sum
    $estimatedKb = [int][Math]::Ceiling($estimatedBytes / 1024)
    New-Item -Path $uninstallKey -Force | Out-Null
    New-ItemProperty -Path $uninstallKey -Name "DisplayName" -Value "webglance" -PropertyType String -Force | Out-Null
    New-ItemProperty -Path $uninstallKey -Name "DisplayVersion" -Value $displayVersion -PropertyType String -Force | Out-Null
    New-ItemProperty -Path $uninstallKey -Name "Publisher" -Value "webglance" -PropertyType String -Force | Out-Null
    New-ItemProperty -Path $uninstallKey -Name "InstallLocation" -Value $InstallDir -PropertyType String -Force | Out-Null
    New-ItemProperty -Path $uninstallKey -Name "DisplayIcon" -Value (Join-Path $InstallDir "webglance.exe") -PropertyType String -Force | Out-Null
    New-ItemProperty -Path $uninstallKey -Name "EstimatedSize" -Value $estimatedKb -PropertyType DWORD -Force | Out-Null
    New-ItemProperty -Path $uninstallKey -Name "InstallDate" -Value (Get-Date -Format 'yyyyMMdd') -PropertyType String -Force | Out-Null
    New-ItemProperty -Path $uninstallKey -Name "UninstallString" -Value "`"$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe`" -NoProfile -ExecutionPolicy Bypass -File `"$uninstallScript`"" -PropertyType String -Force | Out-Null
    New-ItemProperty -Path $uninstallKey -Name "NoModify" -Value 1 -PropertyType DWORD -Force | Out-Null
    New-ItemProperty -Path $uninstallKey -Name "NoRepair" -Value 1 -PropertyType DWORD -Force | Out-Null
}

$uninstall = @"
`$ErrorActionPreference = "SilentlyContinue"
`$dir = "$InstallDir"
`$marker = "$marker"
`$link = "$link"
`$desktop = "$desktopLink"
`$key = "$uninstallKey"
if (Test-Path -LiteralPath `$link) { Remove-Item -LiteralPath `$link -Force }
if (Test-Path -LiteralPath `$desktop) { Remove-Item -LiteralPath `$desktop -Force }
if (Test-Path -LiteralPath `$key) { Remove-Item -LiteralPath `$key -Recurse -Force }
if (-not (Test-Path -LiteralPath `$marker)) {
    "安装目录缺少 webglance 标记，未删除：`$dir"
    exit 0
}
# The script itself is in `$dir ' and is handed over to the system cmd before the directory is deleted after the process is out.
# 脚本自己就在 `$dir 里，先交给系统 cmd 等本进程退出后再删目录。
`$cmd = Join-Path `$env:SystemRoot "System32\cmd.exe"
`$q = [char]34
`$cmdline = "timeout /t 2 /nobreak >nul & rmdir /s /q " + `$q + `$dir + `$q
Start-Process -FilePath `$cmd -ArgumentList @("/c", `$cmdline) -WindowStyle Hidden
"webglance 已卸载（目录会在几秒后删除）：`$dir"
"@
[System.IO.File]::WriteAllText($uninstallScript, $uninstall, (New-Object System.Text.UTF8Encoding $true))

"安装完成：$InstallDir"
"启动：$(Join-Path $InstallDir 'webglance.exe') --html `"$(Join-Path $InstallDir 'index.html')`""

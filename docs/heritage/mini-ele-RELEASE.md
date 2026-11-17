# mini-ele 0.1.0 分发与干净环境验证（阶段18A）

日期：2026-11-16
对象：`build\mini-ele-0.1.0-win64.zip`（Windows x64 便携包，未签名）

## 1. 结论

**通过。** 便携包、安装器、开始菜单快捷方式、HKCU 卸载项、卸载清理与第三方许可证，
在“最小 PATH + 全新用户配置目录 + 无 Python/CMake/Node”的条件下完成闭环。

本轮没有改动引擎二进制；对分发包的改动集中在 `install.ps1`、`package.ps1`、许可证、
第三方声明与 README。最终 exe 仍是阶段17 的 `10,718,734` 字节 /
SHA256 前 16 位 `AD91DEC242CD4EFF`。

> 阶段20（同日随后）：WebAssembly 导入与扩展落地，用同一套打包脚本重打。
> 当前 `build\dist\mini-ele.exe` 为 **11,057,678 字节**，
> SHA256 `783E8FEB5E35C449…`；zip **5,284,058 字节**，
> SHA256 `B878461DD378225C…`。包内 exe 的 wasm 验收 17/0 + 31/0、
> `--selftest-ui` 已复跑；18A 的安装器/干净环境结论不变。
>
> 阶段21（2026-11-17）：WAMR SIMD + GC 默认开启，重新构建并重打包。
> 交付 exe **11,193,870 字节**，SHA256
> `1BEC9E3C3DCAC90F00BFC28FF4B289B04D6DE25ACCB43E99CA89417C38F668EB`；
> zip **5,335,312 字节**，SHA256
> `C16265C06934882697E0A20CCC6293C775F570F6335A3A013C75AA86BD0653BC`。
> 包内 exe 的 wasm 验收 SIMD 10/0、GC 5/0；18A 的安装器机制未改，
> 但本轮未重新跑最小 PATH 安装闭环。
>
> 阶段22（2026-11-17）：文件下载闭环（`miniEle.download` + `<a download>`），
> 重新构建并重打包。交付 exe **11,212,302 字节**，SHA256
> `6EA704316A456B9906F3660536B92BCC6FAC6DA89CC0BDF6F719E4950D645765`；
> zip **5,344,640 字节**，SHA256
> `B054748D3269A58DAC1907E1501A5BB89EB47A5A26BDB71440184173832CC04B`。
> 包内 exe 下载验收 9/0；四页 wasm 10/0、5/0、17/0、31/0 无回归，
> `--selftest-ui` 全过。18A 的安装器机制未改，本轮未重新跑最小 PATH
> 安装闭环。
>
> 阶段23（2026-11-17）：DevTools 控制台最小闭环（console 环形缓冲 + `--dump-log`
> + F12 底部抽屉 + 滚轮翻页），重新构建并重打包。交付 exe **11,906,062 字节**，
> SHA256 `963603BFCE3EE95167B05662869247DAF28C5B00A8CC47EF78A32797EDC91B65`；
> zip **5,354,891 字节**，SHA256
> `937046664ED27571731357A95A23064548C0944989A93F5C9969FEEE71BD25CD`。
> 包内 exe 跑控制台验收页 6 条并画出抽屉；四页 wasm 10/0、5/0、17/0、31/0、
> 下载页 9/0 无回归，`--selftest-ui` **59/0**。18A 的安装器机制未改，本轮未重新
> 跑最小 PATH 安装闭环。
>
> 阶段24（2026-11-17）：Eruda 3.4.3 接管 F12（`assets/eruda.js` 内嵌，八个面板
> 可点开；引擎补 `Node` 常量与 litehtml `pointer-events`）。交付 exe
> **12,420,110 字节**，SHA256
> `1DE193D1252C35C60D1EBC1957C872A9C01DDD29CE4C3C33006C79909B978F03`；
> zip **5,331,042 字节**，SHA256
> `E49990E1CFF3CDE16E5423DE901A0455955596F8F66DFEC9A6728F95B61FADC7`
> （含新增的 `licenses/eruda-LICENSE.txt`）；`build/dist` 45 文件 14,832,649 字节。
> 包内 exe 已复跑 Eruda 面板与三页语料（Vue 4/0、React 11/0、pure-admin 登录页
> 正常）。18A 的安装器机制未改，本轮未重新跑最小 PATH 安装闭环。

## 2. 验证条件

- 解压到独立目录（`build\_clean18a`、`build\_clean18a51`），不复用开发树；
- `PATH` 只保留 `C:\WINDOWS\System32;C:\WINDOWS`，`python` / `cmake` / `node` 不可见；
- `LOCALAPPDATA`、`APPDATA`、`TEMP`、`TMP` 全部指向测试目录下的空配置；
- 开始菜单父目录 `%APPDATA%\Microsoft\Windows\Start Menu\Programs` 事先**不创建**，
  专门验证全新用户配置；
- 安装器分别用 `pwsh` 7 与系统自带 Windows PowerShell 5.1
  （`%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe`）各跑一遍；
- 安装后启动安装目录里的 exe 打开 pure-admin `#/welcome`，1280×800，`--settle 15000`；
- 卸载后等待 6 秒再检查目录、快捷方式、注册表项是否消失。

## 3. 结果

### 3.1 便携包本体（最小 PATH）

| 检查 | 结果 |
|---|---|
| `mini-ele.exe --version` | exit 0，`mini-ele 0.1.0` |
| `mini-ele.exe --selftest-ui` | exit 0，全部通过 |
| `mini-ele.exe --selftest-tray` | exit 0，通过 |
| pure-admin `#/welcome` | exit 0，PNG 64,244 字节，11 个 SVG 图标全部绘制 |

### 3.2 安装器拒绝无标记目录

先在一个非空目录放 `keep.txt`，不带 `-Force` 安装：

- exit 1；
- 提示“安装目录非空且没有 mini-ele 标记……为防误删，请换目录或显式加 -Force”；
- `keep.txt` 保留，目录未被清空。

### 3.3 pwsh 7 安装闭环（`_clean18a`）

| 检查 | 结果 |
|---|---|
| 安装 | exit 0，打印版本 0.1.0、安装目录、开始菜单路径 |
| 安装后状态 | exe=True，shortcut=True，uninstall.ps1=True，marker=True |
| 卸载项 | `DisplayVersion=0.1.0`，`EstimatedSize=12809`，`InstallLocation` 指向安装目录 |
| 安装后启动 | exit 0，PNG 64,244 字节 |
| 卸载 | exit 0 |
| 卸载 6 秒后 | 目录=False，快捷方式=False，注册表项=False，`keep.txt`=True |

### 3.4 Windows PowerShell 5.1 安装闭环（`_clean18a51`）

| 检查 | 结果 |
|---|---|
| 安装 | exit 0，中文输出正常，无乱码 |
| 安装后状态 | exe=True，shortcut=True，uninstall.ps1=True，marker=True |
| 卸载项 | `DisplayVersion=0.1.0`，`EstimatedSize=12809` |
| `UninstallString` | 系统 `powershell.exe -NoProfile -ExecutionPolicy Bypass -File ...\uninstall.ps1` |
| 安装后启动 | exit 0，PNG 64,244 字节 |
| 卸载 | exit 0 |
| 卸载 6 秒后 | 目录=False，快捷方式=False，注册表项=False |

### 3.5 开发自检（不属于便携包自检）

`--selftest-js`、`--selftest-tabs` 依赖源码树 `..\tests` 下的
`fetch_data.json`、`title.html`，包内不含 `tests`。它们在包外失败是夹具缺失，
不是引擎回归。最小 PATH、工作目录 `build` 下复跑：

- `dev-selftest-js` exit 0，全部通过；
- `dev-selftest-tabs` exit 0，全部通过。

因此发布时的包内自检口径是 `--selftest-ui` + `--selftest-tray` + 真实页面；
JS/tabs 自检只在源码树使用。

## 4. 本轮修掉的分发缺口

1. **无标记目录防误删**：非空且没有 `.mini-ele-install` 时默认拒绝，只有显式
   `-Force` 才清空。
2. **开始菜单父目录缺失**：全新用户配置没有 `Programs` 目录时，
   `WScript.Shell.CreateShortcut` 会保存失败。安装器现在先
   `New-Item -ItemType Directory -Force`，再建快捷方式；否则会留下“文件已复制、
   没有快捷方式、没有卸载脚本”的半安装状态。
3. **版本号不再写死**：从包内 `VERSION.txt` 读取，写入卸载项的 `DisplayVersion`。
4. **卸载项补全**：新增 `EstimatedSize`（递归文件字节数换算 KB）与 `InstallDate`。
5. **卸载前标记检查**：目录没有 `.mini-ele-install` 时不执行目录删除。
6. **Windows PowerShell 5.1 编码**：`tools\install.ps1`、`tools\package.ps1`
   改为 UTF-8 BOM（`EF BB BF`），避免 5.1 按 ANSI 读取中文脚本造成乱码。
7. **阶段19 重打包时的 5.1 兼容**：`package.ps1` 的 `-Encoding utf8BOM` 在 5.1
   不存在枚举，改为按 `$PSVersionTable` 选 `utf8BOM` / `UTF8`；冒烟调用原生 exe
   时临时把 `$ErrorActionPreference` 放宽到 `Continue`，避免 5.1 把 stderr 当
   `NativeCommandError` 终止。5.1 与 pwsh 7 两条打包路径均已实跑。

## 5. 安装器行为（用户可见）

```powershell
powershell -ExecutionPolicy Bypass -File install.ps1
powershell -ExecutionPolicy Bypass -File install.ps1 -DesktopShortcut
```

- 默认安装到 `%LOCALAPPDATA%\Programs\mini-ele`，只写 HKCU 和当前用户目录，
  不需要管理员权限；
- 创建开始菜单快捷方式；`-DesktopShortcut` 额外创建桌面快捷方式；
- 卸载项写在
  `HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\mini-ele`；
- 安装目录写入 `.mini-ele-install` 标记；
- 卸载脚本先检查标记，再删除安装目录；快捷方式和注册表项立即删除；
- 可选参数保留：`-NoShortcuts`、`-NoRegistry`、`-DryRun`、`-Force`、
  `-InstallDir`、`-RegistryKeyName`。

## 6. 包内容与哈希

| 产物 | 值 |
|---|---|
| `build/mini-ele-0.1.0-win64.zip` | 5,385,891 字节 |
| zip SHA256 | `705A7B023C896B8E72B5364535C056C544EE800C20150A887D31F8FF0D5F68DA` |
| `build/dist/mini-ele.exe` | 12,573,198 字节 |
| exe SHA256 前 16 位 | `79C4A02DBA7BEE84` |
| `build/dist` | 46 个文件，14,986,865 字节 |
| zip 条目 | 47（含 `app\pure-admin\static\` 一条目录记录，实际文件 46） |
| `licenses/` | 14 个文件（litehtml、lexbor LICENSE+NOTICE、quickjs、SDL3、olive.c、clay、nanosvg、canvas_ity、stb、WAMR、SIMDe、puff、eruda） |

> 阶段26（network 面板数据源，exe +8,704 字节）、阶段27（崩溃诊断，exe +48,640 字节）、阶段28（运行期日志落盘，exe +5,632 字节）、阶段29（`sources` 取源码，exe +2,560 字节）与阶段30（`location` 分段字段，exe +1,536 字节）与阶段31（Network 详情闭环，exe +0 字节、zip +19 字节）、阶段32（MutationObserver 报错复核，exe +512 字节）、阶段33（history 真栈，exe +16,896 字节）、阶段34（锚点/跨文档导航/reload，exe +3,584 字节）、阶段35（文档级后退栈，exe +4,096 字节）、阶段36（`target=_blank` 新标签，exe +3,584 字节）、
> 阶段37（HTTP(S) 顶层文档，exe +6,144 字节）、阶段38（HTTP 文档元数据，exe +2,560 字节）、阶段39（`light-dark()` 与 `color-scheme` 默认色，exe +3,072 字节）、阶段40（HTTP cookie / 会话，exe +0 字节）、阶段41（网络文档相对模块，exe +512 字节）、
> 阶段42（gzip 响应，exe +6,656 字节）后重新打包：zip 5,385,891 字节、
> `build/dist` 46 文件 14,986,865 字节，licenses/ 仍是
> 14 个（五轮都没有引入新第三方；`dbghelp` 是系统导入，`build/mini-ele.map` 只留在
> 构建目录、**不进包**）。

包内另有 `THIRD_PARTY_NOTICES.txt`、`README.txt`、`VERSION.txt`、`install.ps1`、
`app\`、`server\`。

## 7. 已知限制（分发时必须说明）

- **未签名**：没有 Authenticode 签名，Windows SmartScreen 可能提示“未知发布者”；
  这不影响运行，但会降低首次启动的信任体验。
- **UCRT 依赖**：只依赖 Windows 10/11 自带的 UCRT，不需要 VC++ 运行库；不支持
  Windows 7/8。
- **仅当前用户安装**：不做 machine-wide 安装，不写 HKLM，不抢默认浏览器/文件关联。
- **便携包没有卸载器**：便携版删除整个解压目录即可；只有通过 `install.ps1`
  安装后才注册卸载项。
- **内置开发自检不是便携自检**：`--selftest-js`、`--selftest-tabs` 需要源码树
  `tests` 夹具；包内只保证 `--selftest-ui`、`--selftest-tray` 和真实页面。
- **安装脚本需要 PowerShell**：Windows 10/11 自带 5.1 可用；本轮 5.1 与 pwsh 7
  都实测通过。
- **无自动更新、无远程崩溃上报（阶段27 只做本机落盘）、无签名校验**：当前分发模型是“下载 zip、解压、运行/安装”。
- **`target=_blank` 与 HTTP 文档**：`file:///` 和 `http(s)` 的 `target="_blank"` 都会开
  同进程新标签，`window.opener` 固定 `null`；标签已满 6 个时不打开。`window.open`
  仍按独立进程窗口处理。HTTP(S) 顶层文档已可加载；阶段38 把重定向最终 URL 写回
  `location.href` 与相对资源基准，并按响应头 / `<meta>` 解 GBK、GB18030、Big5、
  Shift_JIS、EUC-KR、Windows-1252。HTTP cookie / 会话从阶段40 起由进程级共享 WinHTTP session 接管；阶段41 起网络入口模块与相对 `import` 按 URL 归一化；阶段42 起 gzip 响应自动解压，
  但 br / deflate 未接，cookie 仍不跨进程持久化；未声明 charset
  且非 UTF-8 的文档可能乱码；阶段41 起网络入口模块与相对 `import` 已按 URL 归一化。
- **明暗主题**：`light-dark()` 只按系统主题选分支，元素级 `color-scheme: light` /
  `dark` 的局部强制还没实现；系统深色分支未在本机（浅色主题）实测。`example.com`
  的浅底黑字已恢复。

## 8. 复现命令

```powershell
cd C:\Users\LyuRongjian\Projects\mini-ele

# 打包（不重新构建）
pwsh -NoProfile -File tools\package.ps1 -SkipBuild

# 解压到干净目录
$clean = "build\_clean18a"
Expand-Archive build\mini-ele-0.1.0-win64.zip -DestinationPath "$clean\portable"

# 最小 PATH + 干净用户配置
$env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
$env:LOCALAPPDATA = "$clean\LocalAppData"
$env:APPDATA = "$clean\AppData\Roaming"
$env:TEMP = "$clean\Temp"; $env:TMP = $env:TEMP

# 安装（5.1 用绝对路径，避免清 PATH 后找不到命令）
& "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe" `
  -NoProfile -ExecutionPolicy Bypass `
  -File "$clean\portable\install.ps1" -InstallDir "$clean\Installed"

# 安装后启动
& "$clean\Installed\mini-ele.exe" --html "$clean\Installed\app\pure-admin\index.html" `
  --hash "#/welcome" --dump "$clean\welcome.png" --width 1280 --height 800 --settle 15000

# 卸载并等待
& "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe" `
  -NoProfile -ExecutionPolicy Bypass -File "$clean\Installed\uninstall.ps1"
Start-Sleep -Seconds 6
```

## 9. 一句话

**这个 zip 在只有 Windows 系统 DLL 的干净用户配置下，可解压即用、可安装、可卸载，
卸载后不留目录/快捷方式/注册表项；未签名与 UCRT 依赖是仅有的两项发布侧硬约束。**

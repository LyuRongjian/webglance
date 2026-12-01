<#!
  Stage 17 Part 34: Windows portable package.

  Usage (from the project root or any directory):
    powershell -ExecutionPolicy Bypass -File tools\package.ps1
    powershell ... -File tools\package.ps1 -SkipBuild

  Output:
    build\dist\webglance.exe
    build\dist\index.html
    build\dist\embed\webglance.dll
    build\dist\embed\webglance.dll.a
    build\dist\embed\webglance.lib
    build\dist\embed\include\webglance.h
    build\dist\embed\webglance_embed_host.exe
    build\dist\app\pure-admin\...
    build\dist\README.txt
    build\webglance-0.1.0-win64.zip

  阶段17 第三十四片：Windows 便携包。
  用法（在项目根或任意目录）：
    powershell -ExecutionPolicy Bypass -File tools\package.ps1
    powershell ... -File tools\package.ps1 -SkipBuild
  产物：
    build\dist\webglance.exe
    build\dist\index.html
    build\dist\embed\webglance.dll
    build\dist\embed\webglance.dll.a
    build\dist\embed\webglance.lib
    build\dist\embed\include\webglance.h
    build\dist\embed\webglance_embed_host.exe
    build\dist\app\pure-admin\...
    build\dist\README.txt
    build\webglance-0.1.0-win64.zip
#>
param(
    [string] $OutDir = "build\dist",
    [switch] $SkipBuild
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path $root "build"
$exe = Join-Path $build "webglance.exe"
$dll = Join-Path $build "webglance.dll"
$implib = Join-Path $build "webglance.dll.a"
$embedHost = Join-Path $build "webglance_embed_host.exe"
$embedHeader = Join-Path $root "include\webglance.h"
$stage = if ([System.IO.Path]::IsPathRooted($OutDir)) { $OutDir } else { Join-Path $root $OutDir }
$version = "0.1.0"
# Windows PowerShell 5.1 does not have an utf8 BOM count; UTF8 Take BOM in 5.1 itself, pwsh 7 with utf8 BOM.
# Windows PowerShell 5.1 没有 utf8BOM 枚举；UTF8 在 5.1 本身就带 BOM，pwsh 7 用 utf8BOM。
$utf8BomEnc = if ($PSVersionTable.PSVersion.Major -ge 6) { 'utf8BOM' } else { 'UTF8' }
$zip = Join-Path $build "webglance-$version-win64.zip"

if (-not $SkipBuild) {
    $mingw = Join-Path $root "codeblocks-25.03mingw-nosetup\MinGW\bin"
    if (Test-Path -LiteralPath $mingw) { $env:PATH = "$mingw;$env:PATH" }
    $cmake = (Get-Command cmake -ErrorAction SilentlyContinue).Source
    if (-not $cmake) { $cmake = "C:\Program Files\CMake\bin\cmake.exe" }
    if (-not (Test-Path -LiteralPath $cmake)) { throw "找不到 cmake" }
    # Windows PowerShell 5.1 treats the original exe stderr (including CMake warning) as NativeCommandError;
    # Packing only looks at exit codes.
    # Windows PowerShell 5.1 会把原生 exe 的 stderr（含 CMake warning）当成 NativeCommandError；
    # 打包只看退出码。
    $oldEap = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    & $cmake --build $build
    $buildExit = $LASTEXITCODE
    $ErrorActionPreference = $oldEap
    if ($buildExit -ne 0) { throw "cmake build 失败（exit=$buildExit）" }
}
if (-not (Test-Path -LiteralPath $exe)) { throw "找不到 $exe，先构建" }

if (Test-Path -LiteralPath $stage) {
    Remove-Item -LiteralPath $stage -Recurse -Force
}
New-Item -ItemType Directory -Path $stage | Out-Null
New-Item -ItemType Directory -Path (Join-Path $stage "app") | Out-Null

Copy-Item -LiteralPath $exe -Destination (Join-Path $stage "webglance.exe")
Copy-Item -LiteralPath (Join-Path $root "index.html") -Destination (Join-Path $stage "index.html")

# Phase 43: Distribution with package when embedded. DLL, MinGW Import library, open header file and minimum example host in embed\.
# 阶段43：嵌入运行时随包分发。DLL、MinGW 导入库、公开头文件和最小示例宿主放在 embed\。
if (-not (Test-Path -LiteralPath $dll)) { throw "找不到 $dll，先构建 webglance_embed" }
if (-not (Test-Path -LiteralPath $embedHeader)) { throw "找不到 $embedHeader" }
$embedDir = Join-Path $stage "embed"
New-Item -ItemType Directory -Path (Join-Path $embedDir "include") -Force | Out-Null
Copy-Item -LiteralPath $dll -Destination (Join-Path $embedDir "webglance.dll")
Copy-Item -LiteralPath $embedHeader -Destination (Join-Path $embedDir "include\webglance.h")
if (Test-Path -LiteralPath $implib) {
    Copy-Item -LiteralPath $implib -Destination (Join-Path $embedDir "webglance.dll.a")
}
# The same DLL generated MSVC import library; C ABI does not require additional name correction on x64.
# 同一份 DLL 再生成 MSVC 导入库；C ABI 在 x64 上不需要额外名字修饰。
$makeLib = Join-Path $root "tools\make_msvc_lib.ps1"
if (Test-Path -LiteralPath $makeLib) {
    $oldEap = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    & "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass `
        -File $makeLib -Dll $dll -OutLib (Join-Path $embedDir "webglance.lib")
    $makeLibExit = $LASTEXITCODE
    $ErrorActionPreference = $oldEap
    if ($makeLibExit -ne 0) { throw "生成 webglance.lib 失败（exit=$makeLibExit）" }
}
if (Test-Path -LiteralPath $embedHost) {
    Copy-Item -LiteralPath $embedHost -Destination (Join-Path $embedDir "webglance_embed_host.exe")
}

$pure = Join-Path $root "tests\corpus\pure-admin-thin\dist"
if (Test-Path -LiteralPath $pure) {
    Copy-Item -LiteralPath $pure -Destination (Join-Path $stage "app\pure-admin") -Recurse
    # #/welcome is no longer kicked back to the login page.
    # Do not change corpus per se: feed is only injected into this copy.
    # 便携包里的 demo 预置登录态，双击后 #/welcome 不再被踢回登录页。
    # 不改 corpus 本身：seed 只注入 build\dist 这一份副本。
    $demoIndex = Join-Path $stage "app\pure-admin\index.html"
    if (Test-Path -LiteralPath $demoIndex) {
        $html = [System.IO.File]::ReadAllText($demoIndex, [System.Text.Encoding]::UTF8)
        if ($html.IndexOf('id="demo-seed"') -lt 0) {
            $seed = @'
<script id="demo-seed">try{document.cookie="multiple-tabs=true; path=/";localStorage.setItem("user-info",JSON.stringify({avatar:"",username:"admin",nickname:"admin",roles:["admin"],permissions:["*:*:*"],refreshToken:"mock-refresh",expires:"2026/12/31 00:00:00"}));}catch(e){}</script>
'@
            $html = $html.Replace("</head>", $seed + "</head>")
            [System.IO.File]::WriteAllText($demoIndex, $html, (New-Object System.Text.UTF8Encoding $false))
        }
    }
} else {
    Write-Warning "缺少 pure-admin dist，跳过演示后台"
}

$server = Join-Path $root "tests\xhr_server.py"
if (Test-Path -LiteralPath $server) {
    New-Item -ItemType Directory -Path (Join-Path $stage "server") | Out-Null
    Copy-Item -LiteralPath $server -Destination (Join-Path $stage "server\xhr_server.py")
}

$readme = @"
webglance $version（Windows x64 便携版 / 未签名）

这是 litehtml + Lexbor + QuickJS + SDL3 的桌面 HTML 壳，不是浏览器。
双击 webglance.exe 加载同目录 index.html；命令行：

  webglance.exe --html index.html

装进当前用户（开始菜单 + 卸载项，不抢默认浏览器）：
  powershell -ExecutionPolicy Bypass -File install.ps1
  powershell -ExecutionPolicy Bypass -File install.ps1 -DesktopShortcut
卸载：开始菜单快捷方式 / 设置里的 webglance，或运行安装目录的 uninstall.ps1。

演示页就是包内 index.html；需要看本地请求能力时，可先用任意静态服务器托管页面，
再以 http:// 地址启动。

WebGL 走 PortableGL 软件后端：固定 shim 之外增加受限 GLSL 解释器，支持表达式、
swizzle、texture2D、mix/clamp/step 等简单内置、if/else、for/while/do 循环、++/--、
按值传参的简单自定义函数与 gl_FragCoord/gl_FrontFacing；不支持数组/结构体、纹理数组、
out/inout、递归，解释器不接的形状回退到固定 shim。

宿主嵌入（阶段 1）：
  embed\webglance.dll        嵌入运行时
  embed\webglance.dll.a      MinGW 导入库
  embed\webglance.lib        MSVC 导入库（x64 C ABI）
  embed\include\webglance.h  公开 C ABI
  embed\webglance_embed_host.exe --selftest ..\index.html
  embed\webglance_embed_host.exe --selftest-input
  embed\webglance_embed_host.exe --selftest-url-progress http://127.0.0.1:18123/big
  embed\webglance_embed_host.exe --selftest-url http://127.0.0.1:18123/ http://127.0.0.1:18123/ http-title http-body
  embed\webglance_embed_host.exe --selftest-url-async http://127.0.0.1:18123/ http://127.0.0.1:18123/ http-title http-body
  embed\webglance_embed_host.exe --selftest-url-cancel http://127.0.0.1:18123/slow
  embed\webglance_embed_host.exe --selftest-cookie http://127.0.0.1:18123/cookie-page
  embed\webglance_embed_host.exe --selftest-cookie-read http://127.0.0.1:18123/cookie-read-page
  embed\webglance_embed_host.exe ..\index.html
  embed\webglance_embed_host.exe http://127.0.0.1:18123/
详细约定见包外 README/ARCHITECTURE 或项目 docs\EMBEDDING.md。DLL 已静态收掉
MinGW 运行库，不需要额外分发 libwinpthread-1.dll / libstdc++-6.dll。

分发说明：
  - 本包未做 Authenticode 签名，Windows SmartScreen 可能提示“未知发布者”；
  - 依赖系统自带的 UCRT（Windows 10/11 已有），不需要安装 VC++ 运行库；
  - 第三方许可证见 licenses\ 与 THIRD_PARTY_NOTICES.txt；
  - 安装器只写 HKCU 和当前用户目录，不需要管理员权限；
  - 安装目录带 .webglance-install 标记，安装器不会清空无标记的非空目录。

已支持子集：Vue/React + 常见组件库后台页的布局/样式/图标/表单/XHR/图片（PNG/JPEG/
SVG/WebP、data URI、http(s)）；内联 @font-face 的 ttf/otf/woff1/woff2；cookie jar 与
document.cookie 统一（含 HttpOnly、302 逐跳、落盘）；
WebAssembly（WAMR 解释器，validate/compile/instantiate、
导出函数/内存、函数导入、SIMD、GC）；Canvas 2D；WebGL 1 常用路径（getContext("webgl")、
shader/program/buffer/attribute/uniform/draw/readPixels、Canvas/<img>/ImageData 纹理源、texSubImage2D、颜色×纹理
shader、FBO/render-to-texture、最多 4 个 sampler2D 的同 UV 乘法组合、查询/状态 API，PortableGL 软件后端，受限 GLSL
形状与常量映射见 docs/COMPATIBILITY.md；WebGL2 Lite：getContext("webgl2") + WebGL2RenderingContext，VAO/
instancing/drawBuffers/blitFramebuffer/depth renderbuffer/texStorage2D·3D/texImage3D/getBufferSubData，
GLSL ES 3.00 的 layout/in/out/texture() 简单重写成受限解释器可吃的形状，不追求 conformance）；原生桥 webglance（兼容 miniEle 别名；openFile/saveFile/readFile/
download/notify/openExternal/platform/version、窗口控制、window.open 一窗一进程）。
JIT：共用 SLJIT，默认开启正则安全子集（阶段 54 扩到 ASCII \d/\w/\s、ASCII i；阶段 56 增加
多分支字面量前缀、首字节掩码和 BMH 跳扫）、完整 CSS 选择器（阶段 55 组合子/属性/伪类/列表 +
右到左匹配 + Bloom 祖先过滤 + 文档索引/缓存；阶段 56 增量失效 + 属性索引 + nth + #id 快路径）和
QuickJS JS 非装箱数值 tier（阶段 56 增加 mod/pow、位运算、not/lnot、nip1 与融合等式分支）；
WEBGLANCE_JIT_JS=0 可单独关闭 JS JIT，WEBGLANCE_JIT_SELECTOR=0 可单独关闭选择器 JIT，
6M 次纯数值循环约 16-20 ms（解释器 122-128 ms），选择器链基准约 90→20 ms（4.5x）。

DevTools：F12 打开 Eruda 3.4.3 面板（console / elements / network / resources /
sources / info / snippets / settings）。面板随页面一起跑，可看 DOM 树、console 日志、
本地存储、页面信息；F12 再按一次收起。Ctrl+Shift+D 是轻量日志抽屉（阶段23 的 Clay
抽屉，滚轮翻页、Esc 关闭）。宿主侧 console 环形缓冲（600 行）与无头导出仍在：
webglance.exe --html page.html --dump out.png --dump-log
（打印 [console:级别] 文本）。离屏直开面板：加 --devtools。日志只在内存，进程退出即丢。

明确不支持：真正的 HTTP 服务器、CORS/SameSite/PSL 等完整安全模型、单进程多窗口与 WindowProxy、
完整 WebGL 的复杂 GLSL（数组/结构体、纹理数组、out/inout、递归）与任意纹理组合、音视频、PDF、扩展。细节见 README/ARCHITECTURE。
"@
$readme | Set-Content -LiteralPath (Join-Path $stage "README.txt") -Encoding $utf8BomEnc

# Packed self-mounted installer; the current directory will be used as a source after depressure.
# 便携包自带安装器；解压后 install.ps1 会把当前目录当作安装源。
Copy-Item -LiteralPath (Join-Path $root "tools\install.ps1") -Destination (Join-Path $stage "install.ps1") -Force

# Distribution takes the original third-party licence; deps/ whole package is not inserted.
# 分发时带上第三方许可证原文；不把 deps/ 整个塞进包里。
$licDir = Join-Path $stage "licenses"
New-Item -ItemType Directory -Path $licDir | Out-Null
$licenseMap = @(
    @('deps\litehtml\LICENSE', 'litehtml-LICENSE.txt'),
    @('deps\lexbor\LICENSE', 'lexbor-LICENSE.txt'),
    @('deps\lexbor\NOTICE', 'lexbor-NOTICE.txt'),
    @('deps\quickjs\LICENSE', 'quickjs-LICENSE.txt'),
    @('deps\SDL3\LICENSE.txt', 'SDL3-LICENSE.txt'),
    @('deps\olive.c\LICENSE', 'olive.c-LICENSE.txt'),
    @('deps\clay\LICENSE.md', 'clay-LICENSE.txt'),
    @('deps\nanosvg\LICENSE.txt', 'nanosvg-LICENSE.txt'),
    @('deps\wamr\LICENSE', 'WAMR-LICENSE.txt'),
    @('deps\simde\COPYING', 'SIMDe-COPYING.txt'),
    @('deps\woff2\LICENSE', 'woff2-LICENSE.txt'),
    @('deps\woff2\brotli\LICENSE', 'brotli-LICENSE.txt'),
    @('deps\libiconv\COPYING.LIB', 'libiconv-COPYING.LIB.txt'),
    @('deps\sljit\LICENSE', 'sljit-LICENSE.txt'),
    @('deps\miniaudio\LICENSE', 'miniaudio-LICENSE.txt')
)
foreach($m in $licenseMap) {
    $src = Join-Path $root $m[0]
    if (Test-Path -LiteralPath $src) {
        Copy-Item -LiteralPath $src -Destination (Join-Path $licDir $m[1]) -Force
    }
}
@'
SQLite 3.54.1 -- public domain
https://www.sqlite.org/copyright.html
本包内为 SQLite amalgamation 的编译产物，源码来自 https://www.sqlite.org/2026/sqlite-amalgamation-3540100.zip
'@ | Set-Content -LiteralPath (Join-Path $licDir "sqlite-NOTICE.txt") -Encoding $utf8BomEnc
# LGPL -2.1 Static Link: Attach the libiconv corresponding source code to the package and the recipient can recompile/re-link itself.
# LGPL-2.1 静态链接：随包附 libiconv 对应源码，收件人可自行重编译/重链接。
$libiconvSrc = Join-Path $root "deps\libiconv"
if (Test-Path -LiteralPath $libiconvSrc) {
    Compress-Archive -Path $libiconvSrc -DestinationPath (Join-Path $licDir "libiconv-1.18-source.zip") -CompressionLevel Optimal -Force
}
@'
canvas_ity v1.00 -- ISC license
Copyright (c) 2022 Andrew Kensler

Permission to use, copy, modify, and/or distribute this software for any
purpose with or without fee is hereby granted, provided that the above
copyright notice and this permission notice appear in all copies.

THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
'@ | Set-Content -LiteralPath (Join-Path $licDir "canvas_ity-LICENSE.txt") -Encoding $utf8BomEnc
@'
stb_image / stb_truetype / stb_image_write -- public domain
https://github.com/nothings/stb

The stb libraries are dual-licensed: public domain (Unlicense) or MIT.
webglance uses them under the public domain option. The full notice and
license text is in the header of each stb_*.h source file.
'@ | Set-Content -LiteralPath (Join-Path $licDir "stb-NOTICE.txt") -Encoding $utf8BomEnc
@'
eruda -- MIT License
Copyright (c) 2016-present liriliri

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
'@ | Set-Content -LiteralPath (Join-Path $licDir "eruda-LICENSE.txt") -Encoding $utf8BomEnc
@'
webglance 第三方组件与许可证
==========================

本包不包含完整源码，只包含编译后的 webglance.exe、webglance.dll 与运行所需资源。
下列组件编译进了 exe/DLL；许可证原文在 licenses\ 目录。

- litehtml            BSD-3-Clause        https://github.com/litehtml/litehtml
- Lexbor              Apache-2.0          https://github.com/lexbor/lexbor
- QuickJS (quickjs-ng) MIT                https://github.com/quickjs-ng/quickjs
- SDL3                zlib                https://github.com/libsdl-org/SDL
- olive.c             MIT                 https://github.com/tsoding/olive.c
- Clay                zlib/libpng         https://github.com/nicbarker/clay
- nanosvg             zlib                https://github.com/memononen/nanosvg
- canvas_ity          ISC                 https://github.com/a-e-k/canvas_ity
- WAMR (wasm-micro-runtime) Apache-2.0 WITH LLVM-exception
                                          https://github.com/bytecodealliance/wasm-micro-runtime
- SIMDe                MIT                 https://github.com/simd-everywhere/simde
- woff2 (decoder)      MIT                 https://github.com/google/woff2
- Brotli (decoder)     MIT                 https://github.com/google/brotli
- libiconv             LGPL-2.1            https://www.gnu.org/software/libiconv/
                      （对应源码见 licenses\libiconv-1.18-source.zip，可按 LGPL 重新链接）
- SLJIT                BSD-2-Clause        https://github.com/zherczeg/sljit
- SQLite               Public Domain       https://www.sqlite.org/
- miniaudio            Public Domain/MIT-0 https://github.com/mackron/miniaudio
- eruda                MIT                 https://github.com/liriliri/eruda
- stb_image 等        Public Domain/MIT   https://github.com/nothings/stb

webglance 自身的源代码与资源不因本包授予任何额外许可；使用前请遵守各组件许可证。
'@ | Set-Content -LiteralPath (Join-Path $stage "THIRD_PARTY_NOTICES.txt") -Encoding $utf8BomEnc

"webglance $version`r`nWindows x64`r`nbuilt $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')" |
    Set-Content -LiteralPath (Join-Path $stage "VERSION.txt") -Encoding $utf8BomEnc

# Check first before packing. exe can load default pages and figure out.
# Windows PowerShell 5.1 treats the original exe stderr as NativeCommandError, temporarily relax EAP.
# 打包前先验一遍 exe 能加载默认页并出图
# Windows PowerShell 5.1 会把原生 exe 的 stderr 当成 NativeCommandError，临时放宽 EAP。
$oldEap = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
& $exe --html (Join-Path $stage "index.html") --dump (Join-Path $stage "smoke.png") --width 900 --height 700 --settle 2000 *> (Join-Path $build "_pack_smoke.log")
$smokeExit = $LASTEXITCODE
$ErrorActionPreference = $oldEap
if ($smokeExit -ne 0) { throw "打包冒烟失败（exit=$smokeExit）" }
Remove-Item -LiteralPath (Join-Path $stage "smoke.png") -Force

if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip -Force }
Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $zip -CompressionLevel Optimal
$zipItem = Get-Item -LiteralPath $zip
"打包完成：$($zipItem.FullName)  $([math]::Round($zipItem.Length / 1MB, 2)) MB"
"目录：$stage"

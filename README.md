# webglance

webglance 是一个面向 Windows 桌面的轻量 Web 运行时。目标不是做另一个 Chromium，而是在**不需要 Chromium 级完整兼容**的嵌入场景里替代 WebView2 / 系统 WebView：

- 管理后台、内部工具、数据看板；
- Vue / React 等现代 SPA；
- 以内容展示为主的现代网页；
- 需要单文件、可控体积、可诊断的桌面外壳。

它是 `mini-ele` 引擎的独立分支：litehtml + Lexbor + QuickJS + SDL3 + olive.c + Clay + WAMR。继承的是已验证的渲染、JS、网络和桌面壳能力；从这一版开始，项目目标、品牌、构建产物和路线都归 webglance。

## 当前状态

- 基线：`mini-ele` 阶段 42（gzip 响应解压），源提交 `754895b`。
- 首次构建：`build\webglance.exe`，约 17.42 MB（阶段 64，含 PortableGL / libpsl / libdeflate / BearSSL / IXWebSocket / mbedTLS / zlib / libiconv / SLJIT / SQLite / miniaudio）；便携 zip 15.99 MB（本机未含 pure-admin dist；含语料时约 16.4 MB）。
- 宿主嵌入：`build\webglance.dll` + `include\webglance.h` + `webglance_embed_host.exe` 最小闭环已落地；子 HWND 渲染、加载、求值、缩放、事件回调都有自检与抓图证据。
- 宿主导航：`webglance_navigate` 支持同步 HTTP/HTTPS、302 最终 URL、响应头/`<meta>` charset、gzip/deflate/br 和相对资源基准；`webglance_navigate_async` 把抓取放到后台线程，`webglance_is_loading` 查在途状态，`webglance_cancel_navigation` 做协作式取消。
- 字符集：HTTP 文档按响应头或 `<meta charset>` 解码，统一走 `src/text_encoding.cpp` + libiconv，Windows 与 Android 共用同一实现；覆盖 GBK/GB18030、Big5/Big5-HKSCS、Shift_JIS/CP932、EUC-KR/CP949、windows-1252、UTF-16LE/BE 等，非法字节替换为 U+FFFD，未知编码保留原始字节。
- 登录态：网络层与 `document.cookie` 共用一份 cookie jar，支持 `Domain` / `Path` / `Expires` / `Max-Age` / `Secure` / `HttpOnly` / `SameSite=Lax|Strict|None`；`Domain` 校验走 libpsl（拒绝 `com`、`com.cn`、`github.io` 这类公共后缀）；顶层导航、子资源与 `fetch` 都带 SameSite 上下文；302 逐跳写入并带出 cookie；服务端 Set-Cookie 与页面 JS 写入落盘到 `%LOCALAPPDATA%\webglance\cookies.dat`，重启进程仍保持。
- 网络：GET 200 公开响应按 `Cache-Control: max-age` 做进程内 LRU 缓存；过期后发 `If-None-Match` / `If-Modified-Since`，304 复用正文；跨域 fetch/XHR 自动 OPTIONS 预检并校验 `Access-Control-Allow-Origin` / `-Methods` / `-Headers`；`Content-Encoding: deflate` 走 libdeflate，`gzip` 与 `br` 分别走 zlib 和 Brotli。
- 资源完整性：外链 `<script>` 与 `<link rel=stylesheet>` 的 `integrity` 都校验；Windows 用 BCrypt/CNG，非 Windows 用内置 BearSSL 哈希，不引 TLS 栈。
- WebSocket：`ws://` / `wss://`、文本/二进制/close，IXWebSocket 传输层（mbedTLS TLS + zlib），默认协商 `permessage-deflate`，支持子协议列表；`WEBGLANCE_TLS_CA_FILE` 可指定 Android 用的 CA PEM。
- Web API 子集（阶段 57–60）：IndexedDB（SQLite 落盘、按 origin 隔离，`open`/`createObjectStore`/`deleteObjectStore`/`put`/`add`/`get`/`getAll`/`getAllKeys`/`delete`/`clear`/`count`、`keyPath`/`autoIncrement`、事务 `oncomplete`；阶段 58 增加 `createIndex`/`index`/`indexNames`、`IDBKeyRange`（`only`/`lowerBound`/`upperBound`/`bound`）、`openCursor`/`openKeyCursor`（`next`/`prev`/`nextunique`/`prevunique`、`continue`/`advance`/`update`/`delete`）与索引 `get`/`getAll`/`getAllKeys`/`count`/`openCursor`；阶段 60 增加 `unique` 真约束、`deleteIndex`、`Date` 外键、`abort` 停止后续请求；值仍按 JSON 存，索引按扫描过滤模拟，无 Blob 值/嵌套 keyPath/真正事务回滚）；WebAudio（miniaudio 设备 + 8 个振荡器槽，`AudioContext`/`OscillatorNode`/`GainNode`/`AudioParam` 常用路径，无解码/`AudioWorklet`）；Worker（独立 JSRuntime + 线程 + 消息队列；阶段 59 支持 `file:`/`http(s):`/`data:` 脚本、`{type:'module'}` 静态 `import`、`importScripts()`；阶段 60 增加 `blob:` 脚本、动态 `import()`、`Worker.addEventListener('error'/'messageerror')`、`close` 与异步任务泵；仍无嵌套 Worker/SharedWorker/transferable）。冒烟页 `tests/web_api_smoke.html` 覆盖三条后端、IDBKeyRange/游标/索引/唯一约束、外部/Blob/动态 import Worker；HTTP Worker 另有 `tests/worker_http.html`。
- 三套自检：`--selftest-js`、`--selftest-ui`、`--selftest-tray`。
- JIT 后端（阶段 53–56）：共用 vendored SLJIT（BSD-2-Clause），三个前端——QuickJS 正则安全子集、CSS 选择器（组合子/属性/伪类/列表/`nth`）、QuickJS JS 非装箱数值 tier（R1.1 单点钩子）。选择器在阶段 55 扩到右到左匹配、祖先 BloomFilter、document 级 id/tag/class 索引、查询结果缓存与 Lexbor 解析缓存；阶段 56 再改为增量失效 + 属性/属性值索引 + 右端复合候选 + `:nth-child()`/`:nth-of-type()` + 纯 `#id` 快路径。正则阶段 54 扩到 ASCII `\d`/`\w`/`\s`、ASCII `i` flag；阶段 56 增加多分支字面量前缀、首字节掩码与 BMH 跳扫。JS 数值 tier 在阶段 56 增加 `mod/pow`、`& | ^ << >> >>>`、`not/lnot`、`nip1` 与融合等式分支。正则/选择器/JS 数值 tier 默认开启；`WEBGLANCE_JIT_JS=0` 单独关 JS JIT，`WEBGLANCE_JIT_SELECTOR=0` 单独关选择器 JIT，`WEBGLANCE_JIT=0` 关闭全部；旧模板仅在 `WEBGLANCE_JIT_JS_TEMPLATE=1` 时启用。6M 次纯数值循环从解释器 122–128 ms 降到 16–20 ms；页面级 A/B 见 `benchmarks/jit_page_load.html` 和 `tools/bench_jit_page.ps1`（本机 5 次中位数 137 → 52 ms，约 2.63x）；选择器链 A/B 见 `benchmarks/jit_selector_chain_page.html` 和 `tools/bench_jit_selector_chain.ps1`（90 → 20 ms，约 4.5x）；正则扩展 A/B 见 `benchmarks/jit_regex_advanced_page.html` 和 `tools/bench_jit_regex_advanced.ps1`（scan 29.2x、class 11.1x、i 18.1x）。`--selftest-js` 打印 `regex=... selector=... js=...` 统计。设计与边界见 [docs/JIT.md](docs/JIT.md)。
- 已继承：HTML/CSS 布局与绘制、ESM、fetch/XHR、302/charset、gzip、CSS 变量/grid/flex、SVG 基础、Canvas 2D、WebGL 1 子集 + WebGL2 Lite（PortableGL 软件后端）、WASM SIMD/GC、多标签、托盘、Eruda 面板、iframe 子帧（sandbox、动态增删/改 `src`、同源 DOM 代理 + 跨帧 `postMessage`、子帧独立滚动条）、便携打包。
- ZCat（阶段 68/69，实验）：可选 C 软件画家后端，`WEBGLANCE_ZCAT=1` 时接管 WebGL1/2 的 `drawArrays` / `drawElements` / instanced 绘制；从属性 buffer 取顶点、用 mat4 uniform 做 MVP、按面法线平涂。阶段69 改为**帧级命令缓冲**：每次 draw 只把三角形追加到帧队列，不再逐 draw 排序/填充/标脏；`webgl_pixels()`（画布贴图）、`readPixels`、`clear`、`finish/flush` 或队列超过 8192 个三角形时统一 flush——一次全局远→近排序、一次填充、一次画布脏标记。描边默认关闭（更接近浏览器原生 WebGL）；需要 Zdog 风格隐藏线时设 `WEBGLANCE_ZCAT_EDGE=1`。`WEBGLANCE_ZCAT_TRACE=1` 会在 stderr 打印前 5 次 flush 的三角形/线数，用于确认批处理生效。阶段70 给 ZCat 加了**16 位软件 z-buffer**（每像素 2 字节，默认开启；`WEBGLANCE_ZCAT_ZBUF=0` 可关闭以省内存）和**近平面多边形裁剪**（在齐次空间对 `w≈0` 做 Sutherland-Hodgman，再把裁剪后的多边形扇形拆回三角形，避免贴近/掠过物体时整块面消失）。它仍不实现纹理采样、FBO/MRT、硬件 depth attachment、任意 GLSL、阴影、蒙皮或顶点位移；默认关闭，保留 PortableGL 完整路径。验收页：`tests/zcat_cube.html`、`tests/zcat_cube_gl2.html`、`tests/zcat_drag.html`（二十面体鼠标拖拽，按面着色 + 背面剔除，依赖 `page_mouse_move` / `page_mouse_drag` 派发通用 `mousemove`）、`tests/zcat_island.html`（低多边形浮空岛：岛体/树/岩石/悬浮晶体，页面侧全局三角形排序，自动旋转 + 拖拽环绕 + 滚轮缩放；岛顶按水潭半径留洞，水潭单独填洞且与岛顶共面（y=0），避免大顶面在浅角度盖住水面，也避免水面看起来凸起）、`tests/zcat_resource_model.html`（P0-0.5 资源生命周期：texture/buffer/VAO/program 创建·上传·子上传·删除与 `getBufferSubData`）。阶段70 起 ZCat 的核心光栅从 `src/webgl_host.cpp` 拆到独立模块 `src/zcat/zcat.h` + `src/zcat/zcat.cpp`：`Painter` 持有帧队列、16 位 z-buffer、近平面裁剪、排序填充和描边；`webgl_host.cpp` 只保留 GL 适配（属性/uniform 读取、MVP、`Target` 构造与脏标记），后续 ZCat 算法单独在 `src/zcat` 维护。阶段71 P0-0 进一步把**帧缓冲**收回 ZCat：`src/zcat` 新增 `Framebuffer`，ZCat 的 `clear` / `pixels` / `readPixels` / `resize` 全部使用自有像素缓冲，不再从 `pglGetBackBuffer()` 取像素；legacy PortableGL 路径仍保留给非 ZCat 页面。阶段73 P0-0.5 把 **buffer / shader / program / uniform / 2D texture** 的 CPU 资源对象拆出来：ZCat 下 buffer 保存 CPU 字节、texture 保存 CPU level 像素与过滤/wrap 参数、shader/program 的编译和 link/use/delete 不再调用 `pglCreateProgram` / `pglSetProgramUniform` / `glDeleteProgram`；VAO 目前只做对象生命周期，attribute 状态仍全局，FBO/renderbuffer/3D 纹理留到后续。阶段74 P0-0.6 补齐 **VAO 级 attribute 状态隔离**（每个 VAO 持有自己的 attribute 指针/enabled/element buffer，切换 VAO 恢复对应状态）与 **FBO/renderbuffer CPU 化**（`framebuffer_obj` 持有 `zcat::Framebuffer zfb`，颜色附件可来自 2D texture 或 renderbuffer，深度 renderbuffer 只记录尺寸/格式；绑定 FBO 时绘制/清屏/readPixels 都落到 `zfb`，解绑/删除前回写颜色纹理）。同时新增独立 `src/zcat/gles_zcat.h` + `src/zcat/gles_zcat.cpp`：以 ZCat 为底实现 GLES 2.0/3.x 的 358 个入口，核心 buffer/VAO/shader/program/texture/FBO/draw/readPixels 走真实 CPU 路径，TF/compute/SSBO/查询等入口为近似或占位；该库与 PortableGL 都导出标准 `gl*`，因此作为独立静态库 `zcat_gles` 编译，暂不与主程序同链。GLES3.x 全部 358 个入口的覆盖现状与分阶段计划见 `docs/ZCAT_GLES3_PLAN.md`。阶段75 新增 `src/webgl_host_zcat.cpp` 与独立 `webglance_zcat.exe`：WebGL 宿主的 shader/program、buffer、texture、FBO/renderbuffer、VAO、draw、state、readPixels 全部改为调用 `zcat_gles` 的 `gl*`，每个 canvas 使用独立 `zgl_context`；默认 `webglance.exe` 仍保留 PortableGL，两者并存。
- WebGL 画布标脏（阶段 68/69）：非 ZCat 仍在每次 `drawArrays` / `drawElements` / instanced 后调用 `canvas_changed`；ZCat 只在一帧的第一个 draw 标脏，后续 draw 合并进同一帧，避免几十次 DOM 脏区更新。`clear` 仍单独标脏，`finish/flush` 会把命令缓冲落盘。拖拽示例可直接运行 `run_zcat_drag.cmd`，浮空岛示例运行 `run_zcat_island.cmd`。

## 兼容性契约

“现代 Web 的主流网页能跑”按三层解释，避免把目标误读成“和 Chromium 一样”：

- **A 层，必须可用**：现代管理后台/SPA 的常见栈。ES2020、ESM、fetch/XHR、表单、history/hash 路由、CSS 变量/flex/grid、SVG、Canvas 2D、WebGL 1 常用路径（`getContext("webgl")`、shader/program/buffer/attribute/uniform/draw/readPixels、Canvas/`<img>`/`ImageData` 纹理源、`texSubImage2D`、颜色×纹理 shader、FBO/render-to-texture、最多 4 个 `sampler2D` 的同 UV 乘法组合、状态/查询 API，软件后端 PortableGL；受限 GLSL 解释器支持表达式、swizzle、构造器、`texture2D`、`mix/clamp/step` 等简单内置、`if/else`、`for/while/do` 循环、`++/--`、按值传参的简单自定义函数、`gl_FragCoord` / `gl_FrontFacing` 和常用向量内置，解释器不接的形状回退到固定 shim；方言与常量映射见 `docs/COMPATIBILITY.md`；WebGL2 Lite 提供 `getContext("webgl2")` 与 `WebGL2RenderingContext`，映射 VAO、instancing、drawBuffers/readBuffer、blitFramebuffer、clearBuffer、depth renderbuffer、texStorage2D/3D、texImage3D/texSubImage3D、getBufferSubData，并把 GLSL ES 3.00 的 `layout/in/out/texture()` 简单重写成现有受限解释器可吃的 GLSL ES 1.00 形状；UBO、sampler object、fence、transform feedback、浮点/压缩纹理仍返回空或 no-op，单颜色附件优先）、localStorage/sessionStorage、统一且可持久化的 cookie jar、SameSite/PSL、外部样式与脚本、gzip/deflate/br、HTTP 内存缓存（ETag/Last-Modified/304）、UTF-8/GBK/GB18030/Big5/Shift_JIS/windows-1252/UTF-16 页面、内联与外部 `@font-face`（ttf/otf/woff1/woff2）、WebSocket（ws/wss 文本/二进制/close、permessage-deflate）、SRI、`Intl.NumberFormat` / `DateTimeFormat` / `ListFormat` / `RelativeTimeFormat` 轻量实现、同源 iframe 子文档、`sandbox`（scripts/same-origin/popups）、动态增删 iframe / 动态改 `src`·`srcdoc`、子帧独立滚动条、跨帧 `postMessage`。
- **B 层，尽快补齐**：`position: sticky` 已支持顶部 header 子集（`top:0`/`top:Npx`，只吸顶不处理左右/底部/嵌套滚动容器），阴影/滤镜/动画过渡继续补；`window.open` 的 `closed`/`close`/`focus` 已接真实子进程，跨进程 `opener` 与父子 `postMessage` 仍缺；sandbox 的 `allow-forms`/`allow-top-navigation` 行为（当前只解析位，表单提交与 top 导航本身尚未实现）。
- **C 层，明确后置**：WebGL 的完整 GLSL（数组/结构体、纹理数组、`out/inout` 参数、递归、任意 uniform/纹理组合）；WebGPU、WebRTC、Service Worker、成熟音视频解码、完整 CDP 调试；WebAudio / IndexedDB / Workers 目前只到阶段 57 的轻量常用子集，不是完整语义。

不在范围内：像素级复刻 Chromium、DRM/受保护媒体、依赖 Chromium 私有 API 的页面、完整 DevTools 协议。详细清单见 [docs/COMPATIBILITY.md](docs/COMPATIBILITY.md)。

## 快速开始

构建使用项目内 `codeblocks-25.03mingw-nosetup\MinGW`（不提交 Git）；也可以设置 `WEBGLANCE_MINGW_BIN` 指向自己的 `MinGW\bin`。项目内工具链不存在时，`build.ps1` 会回退到本机 mini-ele 的路径。

```powershell
Set-Location C:\Users\LyuRongjian\Projects\webglance
. .\build.ps1
```

运行：

```powershell
.\build\webglance.exe --html .\index.html
.\build\webglance.exe --html .\index.html --dump frame.png --width 1000 --height 700
```

自检要从 `build` 目录跑，脚本里的相对路径按这个目录设计：

```powershell
Set-Location .\build
.\webglance.exe --selftest-js --width 400 --height 300
.\webglance.exe --selftest-ui --width 900 --height 700
.\webglance.exe --selftest-tray
```

嵌入宿主：

```powershell
Set-Location .\build
.\webglance_embed_host.exe index.html
.\webglance_embed_host.exe --selftest index.html
.\webglance_embed_host.exe --capture index.html _embed.bmp
.\webglance_embed_host.exe --capture-url http://127.0.0.1:18123/gbk _http_gbk.bmp
.\webglance_embed_host.exe http://127.0.0.1:18123/
```

HTTP 导航自检要先起本地 fixture：

```powershell
python tests\http_fixture.py --port 18123
.\webglance_embed_host.exe --selftest-url http://127.0.0.1:18123/ `
    http://127.0.0.1:18123/ http-title http-body
.\webglance_embed_host.exe --selftest-url http://127.0.0.1:18123/redirect `
    http://127.0.0.1:18123/final redirect-title redirect-body
.\webglance_embed_host.exe --selftest-url http://127.0.0.1:18123/gbk `
    http://127.0.0.1:18123/gbk 中文标题 中文正文
.\webglance_embed_host.exe --selftest-url-async http://127.0.0.1:18123/ `
    http://127.0.0.1:18123/ http-title http-body
.\webglance_embed_host.exe --selftest-url-cancel http://127.0.0.1:18123/slow
.\webglance_embed_host.exe --selftest-url-progress http://127.0.0.1:18123/big
.\webglance_embed_host.exe --selftest-input
.\webglance_embed_host.exe --selftest-cookie http://127.0.0.1:18123/cookie-page
.\webglance_embed_host.exe --selftest-cookie-read http://127.0.0.1:18123/cookie-read-page
```

宿主只需要 `webglance.dll`、`webglance.lib`（MSVC）或 `webglance.dll.a`（MinGW）和 `include\webglance.h`；C ABI、线程约束、事件和当前边界见 [docs/EMBEDDING.md](docs/EMBEDDING.md)。

打包：

```powershell
.\tools\package.ps1
```

产物在 `build\webglance-0.1.0-win64.zip` 与 `build\dist\`。

## 目录

```text
webglance/
  src/                引擎与 Win32 外壳，以及 host_api.cpp（嵌入 DLL）
  src/zcat/           ZCat 独立软件画家模块（目标缓冲、帧队列、z-buffer、裁剪、填充/描边）
  include/            webglance.h（公开 C ABI）
  samples/embed_host/ 最小宿主示例，带 --selftest / --selftest-url / --selftest-url-async / --selftest-url-cancel / --selftest-url-progress / --selftest-input / --selftest-cookie / --selftest-cookie-read / --capture / --capture-url
  deps/               vendored 第三方源码（litehtml/lexbor/quickjs/SDL3/...）
  tests/              页面夹具、验收脚本、三套自检入口、http_fixture.py
  tools/              打包、安装、崩溃符号化
  docs/
    COMPATIBILITY.md  兼容性分级与已知缺口
    EMBEDDING.md      宿主接入、事件、线程与当前边界
    heritage/         继承自 mini-ele 的原始 README/架构/路线/准入记录
  CMakeLists.txt      构建定义（exe / object library / DLL / 示例宿主）
  build.ps1           一键构建
```

`docs/heritage/` 保留 mini-ele 的原始工程记录，用于追溯阶段实现与验收证据；它不是 webglance 当前产品的说明。两者冲突时，以根目录 README、`docs/COMPATIBILITY.md` 和 `ROADMAP.md` 为准。

## 下一步

当前最重要的不是继续补零散 CSS，而是把“能替代 WebView”这件事补成产品能力：

1. 嵌入 API 第二阶段已落地：HTTP/异步导航、协作式取消、`LOAD_PROGRESS`、宿主输入/焦点自检、MSVC `.lib`；
2. cookie 已统一并落盘：网络请求、`document.cookie`、302 跳转共用一份 jar，HttpOnly 不暴露给脚本；`SameSite` 与 PSL 已接；
3. WebSocket（IXWebSocket + permessage-deflate）、CORS、deflate/br、HTTP 缓存已落地（外部字体 URL 已接，内联与外部 woff2 均支持）；SRI 已覆盖外链脚本与样式表；
4. `window.open` 的跨进程 `opener` 与父子 `postMessage` 消息桥；阴影/滤镜；
5. JIT 已落地第四版（阶段 56）：共用 SLJIT 后端，接住正则、完整 CSS 选择器与 QuickJS JS 非装箱数值 tier；选择器改为增量索引 + 属性索引 + `nth` + `#id` 快路径，正则加多前缀/首字节掩码/BMH，JS 数值 tier 加取模/幂/位运算/`not`/等式分支。数值 tier 与选择器 JIT 默认开启，页面级 A/B 中页面计时从 137 ms 降到 52 ms（本机 5 次中位数），选择器链从 90 ms 降到 20 ms（4.5x）；后续补 loop-header OSR 与对象 inline cache；
6. 以真实站点和管理后台组成固定验收集。

详见 [ROADMAP.md](ROADMAP.md)。

## 第三方与许可

依赖策略：优先复用轻量、成熟、许可证兼容的开源实现，而不是从头自研；只有当没有合适库、或集成成本明显高于收益时才自己写。便携包体上限为 **20 MB**（阶段 56 未压缩 `webglance.exe` 15,607,310 字节、`webglance.dll` 14,582,798 字节，zip 14,664,389 字节 / 13.99 MB，SHA256 `41A50F02F0B276DCCC9C23D80FDEF1602DDE4B68E847F35FCAF624CFB85F8A29`，其中含 1.6 MB libiconv 源码以便 LGPL 重链接；新增 SLJIT 为 BSD-2-Clause），新依赖必须能解释清楚为什么选它、许可证是否兼容、编译后增加多少体积。

第三方组件及版本记录见 `deps/VERSIONS.md`。各组件按自己的许可证分发；打包脚本会生成 `licenses/`。webglance 自身源码的许可尚未单独声明，发布前需要补齐。

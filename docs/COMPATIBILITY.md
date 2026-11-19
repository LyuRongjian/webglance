# webglance 兼容性分级

这份文档定义“现代 Web 的主流网页能跑”的边界。它不是 Chromium 兼容性承诺，而是产品验收口径。

## 1. 判定原则

一个页面进入 A 层，必须满足：

- 页面按现代浏览器标准写法构建，不依赖 Chromium 私有扩展；
- 不要求像素级还原，但不能出现布局塌陷、正文不可读、主要交互失效；
- 首屏、路由、表单、列表、弹窗、请求这几条主路径能走通。

“主流”指公开站点和常见后台框架的公共用法，不等于“所有网站”。需要重度 WebGL（完整 GLSL、任意纹理组合）、DRM、WebRTC、复杂音视频编辑的页面不在当前目标内。

## 2. 当前基线

继承自 mini-ele 阶段 42，已在三套语料和本地验收页上跑过：

| 能力 | 状态 |
| --- | --- |
| HTML 解析 / DOM / CSS 布局绘制 | 可用，litehtml + Lexbor |
| CSS 变量、flex、grid | 可用 |
| SVG 基础、Canvas 2D | 可用 |
| WebGL 1 子集 | 可用（`getContext("webgl")` 返回上下文，软件后端 PortableGL，见下方缺口表） |
| WebGL2 Lite | 可用（`getContext("webgl2")` + `WebGL2RenderingContext`；VAO/instancing/MRT 接口/`blitFramebuffer`/depth renderbuffer/`texStorage2D`·`texStorage3D`/`texImage3D`/`getBufferSubData` 与 GLSL3 简单重写；不追求 WebGL2 conformance，UBO/sampler object/fence/transform feedback/浮点压缩纹理为 stub） |
| ES2020、ESM、动态 import | 可用 |
| fetch / XHR、302、charset（GBK/GB18030/Big5/Shift_JIS/windows-1252/UTF-16） | 可用 |
| gzip / deflate / br 响应解压 | 可用 |
| cookie（网络层与 `document.cookie` 共用 jar、持久化） | 可用（Domain/Path/Expires/Max-Age/Secure/HttpOnly/SameSite；Domain 边界走 libpsl） |
| localStorage / sessionStorage | 可用（页面级落盘） |
| 多标签、托盘、Eruda 面板 | 可用 |
| WASM（含 SIMD/GC） | 可用 |
| 宿主嵌入（C ABI / 子 HWND） | 可用（load/navigate/async/cancel/progress/eval/resize/事件） |
| 单文件打包 | 可用 |

已知缺口按影响排序：

| 缺口 | 影响 | 当前状态 |
| --- | --- | --- |
| `unicode-range` / 变体字体 | 多语言分区字体、可变字重/字宽的精细排版 | 内联与外部 ttf/otf/woff1/woff2 已支持；`unicode-range` 与可变字体轴未接 |
| 阿拉伯/希伯来等 RTL 文本 | 字形有回退字体但按 LTR 顺序逐字绘制，连写和 RTL 重排不正确 | 字体回退到 Tahoma；没有 bidi/shaping |
| cookie 的 PSL 边界 / 多进程并发 | 二级域名边界已用 libpsl 判；多个实例同时写 jar 仍不精确 | SameSite 已生效；分区 cookie 与并发写未做，最后写入者胜 |
| 宿主 API 的 HTTP 导航已有同步/异步两种 | 异步有 `LOAD_PROGRESS` 和协作式取消，但连接/发送/接收阻塞时进度不能推进、取消要等超时；同步仍会占住 UI 线程 | 已支持 HTTP/302/charset/gzip；进度只统计网络层已收字节 |
| `Intl` 的完整 CLDR 数据 | 多语言货币/日期/复数规则的精细本地化 | 只有轻量 shim：数字、日期、列表、相对时间、排序和复数的最常用路径；不加载 ICU/CLDR |
| WebSocket | 实时通知、协作、IM、部分后台推送 | 已实现 ws/wss 文本/二进制/close；IXWebSocket 传输层默认协商 permessage-deflate，支持子协议列表 |
| SRI / HTTP2 显式协商 | 现代 CDN、部分资源完整性校验 | SRI 已覆盖外链脚本与样式表（Windows BCrypt / 非 Windows BearSSL）；HTTP/2 显式协商未做，仍由 WinHTTP 自动协商 |
| iframe | 嵌入页、部分后台微前端 | 已支持同源/跨域 `src`、`srcdoc`、sandbox（scripts/same-origin/popups）、动态增删与改 `src`/`srcdoc`、子帧独立滚动条；`contentWindow` / 同源 `contentDocument` 是轻量 JS 代理，跨域和 opaque sandbox 只允许 `postMessage`；`allow-forms` / `allow-top-navigation` / `allow-modals` 只解析位，行为未接 |
| `window.open` WindowProxy | OAuth 弹窗、支付回跳、父子页面通信 | 返回统一 WindowProxy；阶段60 的 `closed` 查子进程句柄，`close()` 真正结束子进程，`focus()` 按 PID 置前；跨进程 `opener`、父子 `postMessage` 仍未接，`window.opener` 仍为 `null` |
| JIT（正则 / 选择器 / JS 数值 tier） | 大量 `RegExp.test/exec`、`querySelector(All)`/`matches` 的后台页、纯数值长循环 | 共用 SLJIT；正则接 `capture_count==1` 的 8-bit ASCII 安全子集（多分支字面量前缀 / 首字节掩码 / 长前缀 BMH），复杂语义回退解释器；选择器接组合子、属性与属性值索引、`:nth-child()`/`:nth-of-type()`、纯 `#id` 快路径（结果缓存 + 增量失效，文档顺序恢复），不支持的状态伪类回退 Lexbor；JS 只接数值/局部变量/参数/循环子集，raw double 栈 + `FR0..FR2` 局部，默认开启（`WEBGLANCE_JIT_JS=0` 关闭），对象/属性/调用/异常整函数留解释器；`WEBGLANCE_JIT=0` 可关闭全部；不改 litehtml 样式匹配 |
| IndexedDB / WebAudio / Worker（阶段57–60 子集） | 后台离线缓存、提示音/简单音效、后台计算 | IndexedDB：SQLite 落盘，按 origin 隔离；`open`/`createObjectStore`/`deleteObjectStore`/`put`/`add`/`get`/`getAll`/`getAllKeys`/`delete`/`clear`/`count`、`keyPath`/`autoIncrement`、事务 `oncomplete`；阶段58 增加 `createIndex`/`index`/`indexNames`、`IDBKeyRange`、`openCursor`/`openKeyCursor`、`continue`/`advance`/`update`/`delete` 与索引查询；阶段60 增加 `unique` 真约束、`deleteIndex`、点号 keyPath、`Date` 外键、`abort` 停止后续请求；值仍按 JSON 存，索引是扫描模拟，无 Blob 值/真正回滚。WebAudio：miniaudio 设备 + 8 个振荡器槽，`AudioContext`/`OscillatorNode`/`GainNode`/`AudioParam` 常用路径；无 `decodeAudioData`/`AudioWorklet`/完整节点图。Worker：独立 JSRuntime + 线程 + 消息队列；阶段59 支持 `file:`/`http(s):`/`data:` 外部脚本、`{type:'module'}` 静态 import、`importScripts`；阶段60 增加 `blob:` 脚本、动态 `import()`、`error`/`messageerror` 事件、`close`；无嵌套 Worker、SharedWorker、transferable |
| WebGL 1 子集 / WebRTC / Service Worker / 媒体解码 | 3D、实时通信、离线拦截、音视频播放 | WebGL：`canvas.getContext("webgl")` / `experimental-webgl` 已可用，默认走 PortableGL 软件后端（RGBA8、左上原点、`readPixels` 读回并上下翻转）；约 60+ 个 WebGL 方法与 100+ 常量已绑定，常量在宿主层统一映射到 PortableGL 枚举。GLSL 走两层：受限解释器优先，固定 shim 回退。解释器支持 `attribute/uniform/varying/const`、`void main()`、`float/vec2/vec3/vec4/mat2/mat3/mat4/sampler2D`、四则与 swizzle、构造器、`texture2D`、`mix/clamp/min/max/step/smoothstep/dot/length/normalize/pow/sin/cos` 等简单内置、`sign/trunc/round/exp2/log2/inversesqrt/distance/cross/faceforward/reflect/refract` 等向量内置、局部变量、赋值、`if/else`、`for/while/do` 循环、前缀/后缀 `++/--`、按值传参且最多 32 层调用深度的简单自定义函数、块级作用域、`discard`，fragment 侧可读 `gl_FragCoord` / `gl_FrontFacing`；不接数组/结构体、纹理数组、`out/inout` 参数、递归、`gl_PointCoord`、`gl_FragDepth`、任意 uniform/纹理组合。解释器不接的形状回退到固定 shim（常见 `attribute vec3/vec4 position`、`attribute vec4 color`、`attribute vec2 texcoord`、1–2 个 `uniform mat4`、`varying vec4 color` / `varying vec2 texcoord`，fragment 可写常量色、varying、`texture2D` 或 `vColor * texture2D(...)` 的颜色×纹理组合）；两者都不接时 link 失败并写 info log。纹理源支持 canvas（含 `UNPACK_FLIP_Y_WEBGL` / `UNPACK_PREMULTIPLY_ALPHA_WEBGL`）、`<img>`（复用页面图片解码缓存）、`ImageData`（含 `canvas.getImageData()` 返回的普通数组）与 RGBA/UNSIGNED_BYTE 原始字节，支持 `texImage2D` 6 参数 DOM 源重载和 `texSubImage2D`（7 参数 DOM 源 / 9 参数字节）；FBO/render-to-texture 提供 `createFramebuffer` / `deleteFramebuffer` / `bindFramebuffer` / `framebufferTexture2D` / `checkFramebufferStatus`，颜色附件支持 `COLOR_ATTACHMENT0`，`getParameter(FRAMEBUFFER_BINDING)` 返回当前 FBO；多纹理最多 4 个 `sampler2D`，共用同一组 texcoord，采样结果按分量相乘（适合 base × lightmap/detail 的简单组合）。查询/状态覆盖 `getParameter` 的 viewport/scissor/clear 值/颜色掩码/depth range/FBO 绑定、`getShaderSource`、`getAttachedShaders`、`getActiveAttrib`、`getActiveUniform`、`getShaderParameter` / `getProgramParameter` 常用项，以及 `blendEquation`、`blendEquationSeparate`、`clearDepth`、`depthRange`、`pixelStorei` 的 flip/premultiply 开关。仍无完整 GLSL（数组/结构体、纹理数组、`out/inout`、递归、任意 uniform/纹理组合）、`readPixels` 以外的其他回读；多采样器必须是同一组 UV 的乘法组合。WebGL2 Lite 在同一宿主上提供 `getContext("webgl2")` 和 `WebGL2RenderingContext`（两个 class 共用同一套对象/方法表），`instanceof` 可用；映射 `createVertexArray` / `bindVertexArray` / `deleteVertexArray` / `isVertexArray`、`vertexAttribDivisor`、`drawArraysInstanced` / `drawElementsInstanced`、`drawBuffers` / `readBuffer`、`createRenderbuffer` / `bindRenderbuffer` / `renderbufferStorage` / `framebufferRenderbuffer` / `deleteRenderbuffer`、`blitFramebuffer`、`clearBufferfv/iv/uiv/fi`、`texStorage2D`（转 `texImage2D`）、`texStorage3D` / `texImage3D` / `texSubImage3D`、`getBufferSubData`（缓冲区 CPU 副本）；颜色 renderbuffer 不支持，`glRenderbufferStorage` 只接 depth/stencil，MRT 目前只保证 `COLOR_ATTACHMENT0` 单颜色附件。GLSL ES 3.00 只做简单源码重写：去 `#version` / `precision` / `layout`，vertex `in/out` → `attribute/varying`，fragment `in` → `varying`，全局 `out vec4 x` 删除并把 `x` 替换为 `gl_FragColor`，`texture()` / `textureLod` / `textureGrad` → `texture2D()`；数组、结构体、复杂宏、多颜色输出、UBO、sampler object、fence、transform feedback 仍不接。`three.js` r128 的 `WebGLRenderer` + `RawShaderMaterial`（GLSL3）已经能在该上下文里完成初始化、link、透视投影、深度测试和逐像素着色。Android 侧当前仓库没有平台壳/EGL 构建分支，因此走 PortableGL 回退，GLES 直通路径未启用。WebRTC、Service Worker、媒体解码仍未实现 |
| `position: sticky`、部分阴影/滤镜/动画 | 滚动吸顶、视觉细节偏差 | sticky 已支持顶部 header 子集（`top:0`/`top:Npx`，绘制期对 positioned 子树整体平移）；左右/底部吸顶、嵌套滚动容器、容器底部停止、独立 SVG/Canvas 叠加层仍未支持；阴影/滤镜/动画仅部分支持 |
| 无完整 CDP | 远程调试、自动化测试、断点/堆快照不可用 | Eruda 只提供页内面板 |

## 3. 分层验收

### A 层：主流后台 / SPA（必须通过）

- Vue 3 / React 18 管理后台的登录、列表、表单、弹窗、路由；
- ESM 构建产物、动态 import、fetch/XHR、302 跳转、cookie 登录态；
- CSS 变量、flex/grid、常见表单控件、SVG 图标、Canvas 2D、WebGL 1 常用路径、WebGL2 Lite；
- 同源 iframe 子文档、sandbox、动态增删 iframe、子帧滚动条、`contentWindow`/`contentDocument` 读取、跨帧 `postMessage`；
- localStorage/sessionStorage 的读写和刷新后保持；
- UTF-8、GBK、GB18030、Big5、Shift_JIS、windows-1252、UTF-16 页面与 gzip 响应；
- 1000×700 与 1280×800 两种窗口口径。

现有三套语料：

- `tests/corpus/vue-admin/dist/index.html`
- `tests/corpus/react-admin/dist/index.html`
- `tests/corpus/pure-admin-thin/dist/index.html`

语料目录不随新仓库复制；需要时从 mini-ele 复制，或按 `docs/heritage/mini-ele-ADMISSION.md` 重建。

### B 层：现代内容页 / 常见站点（尽快补齐）

- `position: sticky` 的左右/底部吸顶、嵌套滚动容器与容器边界停止；滚动吸顶、阴影/滤镜、基础动画；
- `window.open` 的跨进程 `opener`/`closed` 信号、跨窗口 `postMessage`；
- sandbox 的 `allow-forms`/`allow-top-navigation`/`allow-modals` 行为（依赖表单提交和原生弹窗本身落地）。

### C 层：明确后置

- WebGL 的完整 GLSL（数组/结构体、纹理数组、`out/inout`、递归、任意纹理组合）；WebGPU、WebRTC；
- WebAudio / IndexedDB / Workers 的完整语义（当前只有阶段57 的轻量常用子集）；
- Service Worker、成熟视频播放/编解码；
- 完整 CDP、断点、堆快照；
- Chromium 私有 API、DRM。

## 4. 验收集准入规则

每个候选站点先记录：

1. 页面用途与框架；
2. 首屏是否可读、主交互是否可点；
3. 控制台是否有阻断性异常；
4. 关键请求是否成功、登录态是否保持；
5. 与 Chromium 截图的差异是否属于“可接受的排版偏差”，而不是功能缺失。

只有同时满足 A 层判定原则，才能把站点加入“已支持”清单。单个站点跑通不等于通用兼容；新能力必须补一条本地夹具和一条真实页面证据。

## 5. 非目标

- 不复刻 Chromium 的像素级排版；
- 不追求 100% Web Platform Tests；
- 不为兼容而伪造浏览器身份去绕过站点检测；
- 不把“能在某个页面打开”写成“兼容 Chromium”。

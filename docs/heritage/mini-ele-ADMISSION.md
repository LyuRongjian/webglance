# mini-ele 阶段17 最终准入报告

日期：2026-11-16
分发与干净环境复验见 `RELEASE.md`（阶段18A）；本文件第 7 节包体已按 18A 最终包更新。

> 阶段22 补充（2026-11-17）：新增文件下载闭环 `miniEle.download` 与
> `<a download>`（8/0，含 12 MiB 流式用例）。它不改变本报告的准入子集；
> 当前包体为 exe 11,212,302 字节、zip 5,344,640 字节，见 `RELEASE.md`。
>
> 阶段23 补充（2026-11-17）：新增 DevTools 控制台最小闭环——`console.*` 与
> 六类未捕获异常进 600 行环形缓冲，`--dump-log` 无头导出，F12 底部抽屉 +
> 滚轮翻页。**它只是日志查看器**：没有 `Runtime.evaluate`、断点/单步、DOM 与
> 样式检查器、网络面板、Sources，也没有崩溃报告落盘；日志只在内存，进程退出
> 即丢。不改变本报告的功能准入子集；当前包体为 exe 11,906,062 字节、
> zip 5,354,891 字节。
目标：把 `mini-ele`（HTML/CSS/JS + litehtml + Lexbor + QuickJS + SDL3）推进到
“明确支持一个子集：Vue 3 / React 18 + Element Plus / Ant Design 常见后台页”。

## 1. 判定

在本报告列出的子集与边界内，**通过准入**。

准入对象是 Vite production build 产出的后台页：
`dist/index.html` + 同目录 hash 路由 + 打包后的 JS/CSS/字体/图片，双击 exe 或
命令行 `--html` 打开即可运行。不承诺任意公网站点，也不承诺下列“未覆盖”清单里的能力。

## 2. 准入门槛与结果

| 门槛 | 样本 | 结果 |
|---|---|---|
| CSS/JS 自动化 | 24 项页面回归 | 23 项 JS 汇总全 0 失败，`rounded_image` 像素取证通过 |
| Vue 3 + Element Plus | `tests/corpus/vue-admin/dist/index.html` | smoke 10/0 |
| React 18 + Ant Design | `tests/corpus/react-admin/dist/index.html` | smoke 11/0 |
| 真实开源模板 | `pure-admin-thin` production build | `#/welcome`、`#/permission/page/index` 正常 |
| 便携包 | `build/dist/mini-ele.exe` | 5 项新能力复验 6/0、5/0、9/0、3/0、3/0 |
| zip 解压复验 | `build/mini-ele-0.1.0-win64.zip` | 解压后 exe 同 hash，`text_style` 6/0 |
| 体积 | 单文件 exe | 11,906,062 字节；zip 5,354,891 字节（阶段23 包） |

### 2.1 Vue 3 + Element Plus smoke（10/0）

- Vue 应用挂载、工作台表格 8 行；
- Element Plus 弹窗打开、必填校验拦截空表单；
- 表单通过后新增一行（8 → 9）、保存后弹窗关闭；
- 路由切到 `#/users`，用户表 50 行；
- 路由切到 `#/settings`，设置页写 `localStorage`；
- 路由切回工作台。

证据：`build/_s69_vue_users.png`。

### 2.2 React 18 + Ant Design smoke（11/0）

- React 应用挂载、工作台表格 8 行；
- Ant Design 弹窗打开、必填校验拦截空表单；
- 表单通过后新增一行（8 → 9）、保存后弹窗关闭；
- 路由切到 `#/users`，用户表 50 行；
- 路由切到 `#/settings`，设置页写 `localStorage`；
- 路由切回工作台。

证据：`build/_s69_react_table.png`。

已知读数：该页日志里的 `文档高度 = 16 px` 与 1100×1000 的实际画面不一致，属
`documentElement` 高度统计口径问题；表格、弹窗、路由与截图均正常，不影响本门槛。

### 2.3 `pure-admin-thin`

- `#/welcome`：1280×800，左侧菜单、顶栏、标签页、内容区正常；
  证据 `build/_s69_admin_welcome.png`；
- `#/permission/page/index`：1280×800，角色选择器、页面权限说明、左侧权限菜单正常；
  证据 `build/_s69_admin_perm.png`；
- `#/system/user` 不在 thin 模板路由表内，落到应用兜底页，不是引擎错误；
- `#/permission/page` 需带 `/index`，否则是应用层 404。

## 3. 明确支持的子集

### 3.1 布局

- block / inline / inline-block / flex / grid / table 布局；
- 绝对/固定/相对定位，`z-index`，`top/right/bottom/left`；
- `width/height/min/max`（length/%/auto）、`box-sizing`、margin/padding；
- `overflow: hidden/auto/scroll` 的裁剪与滚动；
- `table-layout: auto/fixed`，指定列宽、auto 列均分剩余；
- 普通流与定位元素的 `transform: translate()` / `translateX/Y` / `translate3d`。

### 3.2 常用视觉

- 背景色/背景图、渐变、`background-size/position/repeat`；
- `border` / `border-radius` / `border-collapse` / `border-spacing`；
- `box-shadow`（第一条外阴影）、`outline`、`opacity`；
- `filter: grayscale()/invert()`（按元素矩形后处理，嵌套生效）；
- `object-fit` / `object-position`（只 `<img>`）；
- 图片自身圆角、父容器 `overflow:hidden` + 圆角的通用裁剪；
- `text-shadow`（第一条）、`letter-spacing`（px）；
- `color-scheme: light/dark/light dark`，`light dark` 跟随 Windows 明暗。

### 3.3 文本与表单

- 中文字体（微软雅黑/等线）、字号/字重/行高/字距、换行与截断；
- `input/textarea/select/checkbox/radio/button/label`，焦点、输入、`change`；
- `localStorage`、`location` 八字段、`history` 真栈（`pushState`/`replaceState`/`back`/`forward`/`go`，带 `popstate`/`hashchange`；阶段35 起 `back/forward/go` 可跨本地文档；阶段36 起本地与 `http(s)` 的 `target="_blank"` 开同进程新标签、`window.opener` 固定 `null`；
  阶段37 起 `http(s)` 顶层文档、外链 CSS/经典脚本、相对图片与 `fetch()` 可加载；
  阶段38 起重定向最终 URL 写回 `location.href`，GBK/GB18030 等按响应头或 `<meta>` 解码；
  阶段39 起 `light-dark()` 按系统明暗选色，`color-scheme: light dark` 不再误判；
  阶段40 起 HTTP cookie / 会话由进程级共享 WinHTTP session 维护，Set-Cookie 可跨资源与 302 链；
  阶段41 起网络文档的入口 `type=module`、相对静态 `import` 与根路径动态 `import()` 按 URL 归一化；
  阶段42 起 gzip 响应自动解压）、hash 路由；
- DOM API、query/几何、事件冒泡/捕获、`getComputedStyle` 常用属性；
- 原生桥、canvas 2D、SVG 图标、data URL 图片。

### 3.4 JS 与模块

- QuickJS 执行 classic script 与 ESM；
- 静态 `import`、动态 `import()`、同目录相对路径、Vite 产物的 chunk 加载；
- `MutationObserver` 驱动的框架更新、`requestAnimationFrame` 定时推进；
- WebAssembly（WAMR 2.4.5 解释器 + REF_TYPES + SIMD + GC）：`validate`、
  `compile`、`instantiate`、`instantiateStreaming`、`Module`、`Instance`、导出函数
  （i32/i64/f32/f64，i64 用 BigInt）、函数导入、memory/table/global 导入、
  独立 `new WebAssembly.Memory` / `Table` / `Global`、导出内存
  （`buffer` 缓存 + `grow`）。验收页 `tests/wasm_host.html` 17/0、
  `tests/wasm_host_ext.html` 31/0、`tests/wasm_simd.html` 10/0、
  `tests/wasm_gc.html` 5/0。

## 4. 明确不承诺

- Web Worker、Service Worker、iframe；
- WebAssembly 的 shared memory / Atomics、memory64、multi-memory、多模块、线程、
  WASI；relaxed SIMD 与 GC 的完整 JS 值边界（struct/array/anyref/externref
  不作为 JS 值暴露）；
- 任意公网站点、需要登录/验证码/CORS 的线上页面；
- `rotate/scale/skew`、3D transform、`transform-origin` 动画；
- `filter` 的 `blur/brightness/contrast/sepia/drop-shadow`、`backdrop-filter`；
- 多阴影、`inset` 阴影、`box-shadow` 的 spread 精确还原；
- `@media (prefers-color-scheme)` 等 `prefers-*` 媒体查询（litehtml 的 media
  query 不识别；组件库的 `.dark` 类切换仍可用）；
- 复杂图表库、拖拽排序、虚拟滚动、富文本编辑器、视频播放；
- Chromium 级 DevTools：`Runtime.evaluate`、断点/单步、DOM/样式检查器、网络面板、
  Sources、`chrome-devtools-frontend` 前端接入；崩溃报告落盘与 minidump；
  `console` 日志超过 600 行会被淘汰，且不落盘；
- Eruda 面板的"够用即止"边界：`sources` 只列当前文档一个 def，取不到外链脚本
  源码（没有网络栈与 SourceMap）；`network` 有行，注入之后发起的请求头、
  POST `data` 与响应体都有（阶段31）；但页面加载期（注入前）的请求不在表里，
  Size 不是网络层真实字节数；图标字体
  （`@font-face` + base64 WOFF）阶段25 起已登记并渲染九个图标字体（外部 `url()` 字体文件与 woff2 仍不支持）、
  阶段32 复核：当前构建在 8 个场景（简单页、net_panel、sources、async_observe、
  React / pure-admin 语料、隐藏窗口态、hide/show 各两次）里都不再出现 eruda
  初始化期的 `cannot read property 'get' of undefined`；回调异常仍会带 stack
  进 console 与运行日志，便于复发时定位；
- 像素级还原与浏览器逐帧一致；只保证常见后台页的结构、布局与交互可用。

## 5. 已知近似与边界

- `filter` 是按元素矩形做后处理，不是离屏组；元素溢出矩形或与兄弟重叠时可能被
  多滤一次；
- `transform` 只支持 translate，且只改绘制偏移，不改布局；`offsetLeft/Top`
  保持未平移坐标；
- WebAssembly 的 memory/table/global 导入走宿主预绑定：导入 memory 复制宿主初值并
  重放模块 data 段，导入 global 是活引用，导入 table 只接受 null 或本实例导出函数
  （不能塞任意 JS 函数）；bound table 的 `grow` 暂不支持；shared memory、
  memory64、multi-memory、WASI 仍不支持；SIMD 已覆盖 i32x4/v128/f32x4/shift/splat，
  GC 已覆盖 struct/array/i31 数值导出，GC table 用函数引用对象（跨实例引用与任意
  JS 函数不在内）。导入 memory 的宿主预填发生在
  `instantiate` 之后（WAMR 在 `instantiate` 内执行 start），因此 start 函数读不到
  宿主预填值；导入 table 的宿主预填项也不会搬进 WAMR table，只能在实例化后
  `set` 本实例导出函数。需要这两类语义的模块暂不承诺。导出内存的 `buffer` 在 `grow`
  后按浏览器语义 detach 旧视图；WAMR 单模块构建的 memory squash 已在构建期补丁
  关闭，`grow` 不再恒为 -1；
- `text-shadow` 只取第一条；blur 用 9 点近似，不是高斯卷积；
- `letter-spacing` 宽度包含最后一个字符后的 spacing；`%` 未完整解析；
- `box-shadow` 只取第一条外阴影，spread 用外环近似；
- `outline` 的行内盒不画，虚线/点线按实线画；
- 圆角裁剪只影响绘制掩码，不改布局/滚动，不支持 `clip-path`/`mask`；
- `object-fit/object-position` 只对 `<img>`，背景图/canvas/内联 SVG 不走这条；
- `transition/animation` 只取静态终态，不按时间插值；
- `location.assign/replace` 处理**同文档**的 path/query/hash，也处理指向另一个
  本地 `file:///` HTML 的跨文档导航（阶段34：意图交给主循环下一帧重建，
  `?query#hash` 保留进新文档）；`reload()` 重读当前 `location.href`。`<a href>`
  同标签点击走同一条路。阶段35 起文档级 `back/forward/go` 可用：每个标签一条
  URL 栈，`assign` 压栈、`replace` 截断前进、`reload` 保当前条；只存 URL，旧文档
  `history.state` 与同页多条 `pushState` 不恢复，跨文档恢复不补发 `popstate`。
  `http(s)://` 跨文档从阶段37 起支持：顶层文档由 WinHTTP 取字节，外链 CSS / 经典脚本 /
  相对图片 / `fetch()` 按文档 URL 目录取；阶段38 起重定向后的最终 URL 写回
  `location.href` 与相对资源基准，`Content-Type` 的 charset 优先、其次扫前 4 KB 的
  `<meta charset>`，GBK / GB2312 / GB18030 / Big5 / Shift_JIS / EUC-KR / Windows-1252
  转 UTF-8 后再解析。HTTP cookie / 会话从阶段40 起由进程级共享 WinHTTP session 接管；
  阶段41 起网络入口模块与相对 `import` 按 URL 归一化；阶段42 起 gzip 响应自动解压，
  但 br / deflate 未接，cookie 不跨进程持久化，
  `document.cookie` 与 HTTP jar 不互通；未声明 charset 且非 UTF-8 的文档
  可能乱码；重定向后的外链 CSS/脚本仍按请求 URL 算基准；网络文档里的相对
  `type=module` 从阶段41 起按 URL 归一化。阶段39 起 litehtml 颜色解析认 `light-dark(a,b)`，
  按系统明暗选分支，`color-scheme: light dark` 的紧凑串按"跟随系统"处理；
  元素级 `color-scheme` 局部强制尚未实现。本地 `file:///` 与 `http(s)` 的 `target="_blank"` 都会开
  同进程新标签（阶段36/37，`window.opener` 固定 `null`），标签满 6 个时不打开；
  `popstate`/`hashchange` 同步派发（浏览器放在任务队列里）；

- `table-layout: fixed` 只在表宽明确时生效；不重分摊 `colspan`；不做
  `border-collapse` 列宽补偿；
- React 页面日志的 `文档高度 = 16 px` 是统计口径问题，未改引擎。

## 6. 复现

```powershell
cd C:\Users\LyuRongjian\Projects\mini-ele

# 构建
$env:PATH="C:\Users\LyuRongjian\Projects\mini-ele\codeblocks-25.03mingw-nosetup\MinGW\bin;$env:PATH"
& "C:\Program Files\CMake\bin\cmake.exe" --build build

# WebAssembly 验收（17/0）
.\build\mini-ele.exe --html tests\wasm_host.html `
  --dump build\_wasm_host.png --dump-text out --width 900 --height 600 --settle 3000

# WebAssembly 导入 / 独立对象 / streaming 验收（31/0；tests 目录自带 add.wasm）
.\build\mini-ele.exe --html tests\wasm_host_ext.html `
  --dump build\_wasm_ext.png --dump-text out --width 900 --height 700 --settle 4000

# Vue / React 语料
.\build\mini-ele.exe --html tests\corpus\vue-admin\dist\index.html `
  --dump build\_s69_vue_users.png --width 1100 --height 1000 --settle 12000
.\build\mini-ele.exe --html tests\corpus\react-admin\dist\index.html `
  --dump build\_s69_react_table.png --width 1100 --height 1000 --settle 12000

# pure-admin
python build\_seed.py
.\build\mini-ele.exe --html tests\corpus\pure-admin-thin\dist\index.html `
  --hash "#/welcome" --dump build\_s69_admin_welcome.png `
  --width 1280 --height 800 --settle 15000
.\build\mini-ele.exe --html tests\corpus\pure-admin-thin\dist\index.html `
  --hash "#/permission/page/index" --dump build\_s69_admin_perm.png `
  --width 1280 --height 800 --settle 15000
python build\_unseed.py

# 打包
pwsh -NoProfile -File tools\package.ps1
```

单页新能力复验：

```powershell
.\build\mini-ele.exe --html tests\text_style.html --dump build\_s66_text.png `
  --width 520 --height 420 --settle 1800
.\build\mini-ele.exe --html tests\table_fixed.html --dump build\_s67_table.png `
  --width 760 --height 620 --settle 1800
.\build\mini-ele.exe --html tests\transform_flow.html --dump build\_s68_flow.png `
  --width 760 --height 620 --settle 1800
.\build\mini-ele.exe --html tests\filter_nested.html --dump build\_s68_filter.png `
  --width 760 --height 620 --settle 1800
.\build\mini-ele.exe --html tests\color_scheme_light_dark.html --dump build\_s68_color_ld.png `
  --width 500 --height 300 --settle 300
```

## 7. 包体

| 产物 | 字节 | SHA256 前 16 位 |
|---|---|---|
| `build/mini-ele.exe` | 12,573,198 | `79C4A02DBA7BEE84` |
| `build/dist/mini-ele.exe` | 12,573,198 | `79C4A02DBA7BEE84` |
| `build/mini-ele-0.1.0-win64.zip` | 5,385,891 | `705A7B023C896B8E` |

> 阶段26（network 面板数据源）、阶段27（崩溃诊断）、阶段28（日志落盘）、阶段29（`sources` 取源码）、阶段30（`location` 分段字段）、阶段31（Network 详情闭环）、阶段32（MutationObserver 报错复核）、阶段33（`history` 真栈）、阶段34（锚点/跨文档导航/reload）、阶段35（文档级后退栈）、阶段36（`target=_blank` 新标签）、阶段37（HTTP(S) 顶层文档）、阶段38（HTTP 文档元数据）
> 与阶段39（`light-dark()` 与 `color-scheme` 默认色）、阶段40（HTTP cookie / 会话）、
> 阶段41（网络文档相对模块）、阶段42（gzip 响应）后重新打包：exe 12,573,198 字节
> （阶段39 +3,072，阶段40 +0，阶段41 +512，阶段42 +6,656）、zip 5,385,891 字节、
> `build/dist` 46 文件 14,986,865 字节
> （含 `licenses/puff-zlib-LICENSE.txt`）。

## 8. 一句话结论

**Vue 3 / React 18 + Element Plus / Ant Design 的常见后台页（表格、表单、弹窗、
分页、侧边栏、hash 路由）在 Vite production build 下可双击 exe 运行；**
超出第 4 节清单的能力不在本次承诺内。

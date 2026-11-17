# mini-ele

一个自研的轻量桌面应用外壳：**用 HTML + CSS + JS 写界面**，跑在自己的微型渲染内核上，不依赖 Chromium、不依赖系统 WebView。

定位不是"替代 Electron 的成品"，而是"能自己掌控每一行的迷你 Electron"：**单文件体积上限 15 MB**（2026-11-13 用户拍板，当前 **12,573,198 字节 / 约 11.99 MiB**，占 15 MiB 的 79.94%，余量约 3.02 MiB），启动毫秒级。

---

## 技术栈（已拍板）

| 层 | 组件 | 职责 | 许可 |
| --- | --- | --- | --- |
| 窗口 / 输入 / 事件循环 | SDL3 | 创建窗口、鼠标键盘、主循环 | Zlib |
| HTML 解析 + DOM | **Lexbor**（已接入，`--parser lexbor`） | HTML → DOM 树 | Apache-2.0 |
| CSS 布局 | **litehtml** | 盒模型、流式布局、行内盒、margin 折叠 | BSD-3 |
| 光栅化 | **olive.c** | 矩形 / 圆角 / 填充 / 裁剪 → RGBA 帧缓冲 | MIT |
| `<canvas>` 2D | **canvas_ity**（阶段14 引入，单头 + 宏开实现） | 只画"某块画布自己的 RGBA8 位图"，由外壳贴回页面；和 olive.c 的分工见 `ROADMAP.md` 阶段14 | ISC |
| 文字 | **stb_truetype.h** | TTF 字形烘焙 + 图集 | Public Domain |
| 图片 | **stb_image.h** | png/jpg 解码 | Public Domain |
| JS 引擎 | **QuickJS**（quickjs-ng，阶段3 已接入） | ES2023 执行 + DOM 绑定 | MIT |
| WebAssembly | **WAMR**（阶段19 接入，阶段20 扩展，阶段21 SIMD+GC，tag `WAMR-2.4.5`） | 解释器 + FAST_INTERP + REF_TYPES + SIMD（SIMDe）+ GC；`validate/compile/instantiate/instantiateStreaming`、Module/Instance、独立 Memory/Table/Global、memory/table/global 导入、struct/array/i31 | Apache-2.0 WITH LLVM-exception |
| 原生外壳 | **Clay**（阶段5 已接入） | 菜单 / 面板布局，只算布局不画像素，与页面渲染完全隔离 | MIT |
| 托盘 | **Win32 Shell_NotifyIcon**（阶段5 收尾） | 系统 shell32，不引入新库；独立线程 + 隐藏窗口，不碰 SDL 消息泵 | 系统 API |

> 阶段1 先用 **litehtml 自带的 HTML 解析器**，把渲染管线跑通；阶段2 再把 DOM 后端换成 Lexbor，逐步替换，不要一步到位。
> **现状**：阶段14 canvas 2D 已验收；**阶段15 体验打磨前四片全部验收（标题跟随 + 滚动位置保持 / blit-scroll + 多矩形脏区 / 多标签 + 拖拽打开 / 阶段5 两项遗留：菜单开合只脏条带、托盘自绘 `.ico`）**；**阶段16 前两片已验收：第一片 Unicode / IME 文本输入 + 码点光标（中文、全角标点、emoji 都能打进 `<input>`，Backspace / ←→ 按码点跨）；第二片点击聚焦 + 点选落点 + 选区（点进框里按 x 找最近字符边界、`Shift` 扩选、`Ctrl+A`、按住左键拖选、有选区打字/退格整段替换，选区画浅蓝底且字仍可见）**；**阶段17 第一片已落地：`<script src>` 读本地文件、按文档顺序执行（外链与内联共用一个全局；`type="module"` 与网络地址明确跳过并记账，JS 异常开始带 stack）**；**阶段17 第二片已落地：DOM 核心 API（`document.createElement/createTextNode/createComment`、`appendChild/insertBefore/removeChild/replaceChild`、`parentNode/firstChild/lastChild/nextSibling/previousSibling/childNodes/children/nodeType/nodeName/nodeValue`、`innerHTML` 读写、`<template>.content`、`cloneNode`、`HTMLElement/SVGElement/Element` 占位构造器）——Vue 3.5.13 IIFE（global）构建已经能挂载、按状态增删并重绘；事件派发改按坐标命中（不再依赖 hover 残留）**；**阶段17 第三片已落地：`<script type="module">` + 静态 `import`（classic 先跑、module 后跑的两趟执行，首个页面的第三方库搬成 ESM 也照样挂载）**；**阶段17 第四片已落地：查询与几何——`document/element.querySelectorAll`、`element.querySelector`、`matches`、`closest` 走 **Lexbor 自带的 CSS 选择器引擎**（组合符、属性选择器、`:nth-child` 都认），`getBoundingClientRect` 给视口坐标、`scrollIntoView` 滚页面；第二片遗留的"行内小按钮能否命中"用校准色块实测补证（能命中）**；**阶段17 第五片已落地：属性家族——`classList`（DOMTokenList 活视图：`item/add/remove/toggle/replace/contains/length/value`，每次当场读写 `class` 属性）/ `dataset`（**Proxy**，读就查 `data-*`、写就设属性，驼峰↔`data-kebab` 双向）/ `element.attributes` 与 `getAttributeNames`（快照数组）/ `toggleAttribute`（含 force）/ `outerHTML` 读写（属性值转义 `& " < >`、void 元素不写尾标签、`<template>` 序列化 content）/ `insertAdjacentHTML`·`insertAdjacentText` 四位置（非法位置不插不炸）；顺带修掉"**空值属性加不上**"的旧 bug（`setAttribute('hidden','')` / `toggleAttribute('hidden')` 从此生效）以及 `outerHTML =` 的**死循环**（根因是 Lexbor 裸链接插入 + 解析容器不是 fragment，见 `ARCHITECTURE.md` §8.29.3）**；**阶段17 第六片已落地：异步与观察者——`queueMicrotask`（与 `Promise.then` 同属一个检查点，由单一出口 `drain_microtasks()` 统一清空）、`MutationObserver`（子节点/属性/字符数据三类记录，带 `addedNodes` / `removedNodes` / `attributeName` / `oldValue`，`takeRecords` / `disconnect`，可同时盯多个节点且各自选项独立）、`CustomEvent` / `Event` + `dispatchEvent`（`detail`、冒泡、`preventDefault` 认 `cancelable`、`stopPropagation`）；改 DOM 的地方只记纯 C 账本、到检查点才打包成 JS 回调；顺带修掉 observer 的 double free 崩溃（退出码 `-1073741819`）**；**阶段17 第七片已落地：动态 `import()` 与 `import map`（`<script type="importmap">` 的 `imports` 表把裸模块名映到本地文件；`import("./x.js")` 与静态 `import` 走同一套加载器）、`document.elementFromPoint`（按视口坐标命中，空白处给 `null`）、`window.scrollTo/scrollBy/scrollX/scrollY/pageYOffset`（`{top:…}` 形态也收，负值夹 0）、`attributes` 升成 **NamedNodeMap 活视图**（`length` / `[i]` / `item` / `getNamedItem` / `setNamedItem` / `removeNamedItem`，`setAttribute` 后 map 自己变长）、`insertAdjacentElement` 四位置（搬家不复制）、页面 `<template>` 的 `outerHTML` / `.content` 补上（解析产物的 content 片段登记进旁表）；顺带修掉注释序列化恒为 `<!---->` 的旧 bug**；**阶段17 第八片已落地：`document.elementsFromPoint`（顺着命中元素的祖先链由内向外收，空白处给空数组）、`document.caretPositionFromPoint`（编辑框里按 x 找最近码点边界，offset 与 `selectionStart` 同口径；非编辑元素退化为首个子文本节点 + offset 0）、`classList` 的 `keys/values/entries/forEach` 与 `[Symbol.iterator]`（真迭代器，能 `for-of` / 展开，读的是活视图）、`tagName` 按浏览器对齐成大写（`nodeName` 早已大写）、import map 的 `scopes`（按引用方模块 URL 最长前缀匹配，回落顶层 `imports`；映射值按**页面目录**折绝对路径）与模块归一化缓存（键 = 引用方 + 原始 spec，只省计算、每次仍交一份新字符串）+ 为 caret 新增宿主钩子 `caret_at_x`**；**阶段17 第九片已落地：网络通道与剩余小 API——`<script src="http(s)://…">` 走 WinHTTP 取回并按文档顺序执行（非 2xx 不执行，404 只记一行日志）、网络模块（`import "https://…"` 直接可加载，模块内的相对 import 按 URL 规则折成绝对 URL，模块名就是 URL 本身）、`classList` 的 token 合法性（空串抛 `SyntaxError`、含 ASCII 空白抛 `InvalidCharacterError`；`add("a b")` 不再偷偷按空格拆词）、`offsetParent`（近似：最近祖先元素）与 `getClientRects`（退化为单元素数组）**；**阶段17 第十片已落地：`getComputedStyle`——`getComputedStyle(el)` 返回计算样式快照（`display / position / visibility / overflow / text-align / z-index / color / background-color / font-size / line-height / margin×4 / padding×4 / border-*-width / top·right·bottom·left / width / height`，另有 `opacity=1`、`transform=none` 两个"litehtml 不支持、渲染事实就是初始值"的项），驼峰属性与 `getPropertyValue("font-size")` 两套读法；元素内联 `style` 里声明过的值**立刻**可见（改 `style` 后马上读就是新值，不必等下一次重建），其余字段走 litehtml `css_properties`；`font-family` / `font-weight` 这类它没存的值给空串、不编值；新增 `tests\computed_api.html` 28 项断言全过**；**阶段17 第十一片已落地：`Range` / `Selection`——`document.createRange()` 给四字段边界（字符数据按码点、元素按子节点下标），`setStart/setEnd`、`setStartBefore/After`、`setEndBefore/After`、`selectNode(Contents)`、`collapse`、`cloneRange`、`compareBoundaryPoints`、`toString`、`deleteContents` / `cloneContents` / `extractContents`（文本段）、`insertNode`、`surroundContents`；`window.getSelection()` 与 `document.getSelection()` 返回同一个惰性单例，带 `removeAllRanges / addRange / getRangeAt / collapse(ToStart/ToEnd) / selectAllChildren / deleteFromDocument / containsNode / toString` 与 `anchorNode / focusNode / anchorOffset / focusOffset / rangeCount / isCollapsed / type`；新增 `tests\range_api.html` 34 项断言全过；选区不画高亮、元素级删除/克隆未做**；**阶段17 第十二片已落地：`contenteditable` 与表单剩余约束——`contenteditable`（空属性 / `true` / `plaintext-only`）进焦点链与编辑链（点击聚焦、打字、Backspace/Delete、Enter 换硬换行、上下方向键跨行同列、Home/End 行首尾），`contentEditable` / `isContentEditable` / `tabIndex` 三个 JS 访问器；`disabled` / `readonly` 阻止修改、`maxlength` 按码点拦截、`Tab` 跳过 disabled 控件；`<textarea>` 支持多行光标矩形与 Enter，单行输入框粘贴多行会丢掉换行；`Ctrl+C/V` 走 SDL 剪贴板，双击选词、三击选行；顺带修掉 Lexbor **布尔属性 value=NULL 被误判成"属性不存在"** 的老 bug（`readonly` / `disabled` / `checked` 这类空值属性从此 `getAttribute` 读得到）+ 新增 `tests\contenteditable_api.html` 20 项断言全过**；**阶段17 第十三~十五片（观察者 / Web Components）**：`ResizeObserver` / `IntersectionObserver`（100 ms 轮询几何，初始尺寸与相交状态、`rootMargin` / `threshold`）、Custom Elements（注册表、解析期与 `createElement` 升级、连接/断开/属性回调）、Shadow DOM（`attachShadow` + 影子根容器真实参与布局）、`tabIndex` 可写、编辑框无选区时 `Ctrl+C` 回落到页面级 Selection；`tests\observers_api.html` 20 项、`tests\webcomponents_api.html` 34 项全过**；**仍未做**：密码框圆点、textarea 的软换行视觉断行（只按 `\n` 切）、contenteditable 输入会整体重写元素文本（会抹掉内部行内标签）、Shadow DOM 样式不封闭 / slot 不做投影。默认解析器是 **Lexbor**（`--parser lexbor`），`--parser gumbo` 仍可切回做对照，出图逐字节相同；

> **阶段20 已落地：WebAssembly 导入与扩展**。在阶段19 的基础上补齐
> `WebAssembly.Memory` / `Table` / `Global` 三个独立构造器与 memory/table/global
> 导入（memory 复制宿主初值并重放 data 段、global 活引用、table 绑定模块函数索引）、
> `instantiateStreaming` + `Response.arrayBuffer()`；`Module.imports` 按
> function/memory/table/global 输出。WAMR 打开 `REF_TYPES=1`（+16 KB，
> `table.get/set` 过校验）；阶段20 当时 SIMD/GC/WASI/JIT 仍关闭，阶段21 已把
> SIMD 与 GC 默认打开（见下段与 `ARCHITECTURE.md` §8.97）。
> 验收页 `tests/wasm_host.html` 17/0、`tests/wasm_host_ext.html` 31/0。
>
> **阶段21 已落地：WAMR SIMD + GC 默认开启**。SIMD 在 Windows 上必须走
> vendored SIMDe（`deps/simde` v0.8.2）并定义 `WASM_ENABLE_SIMDE=1`，只开
> `WAMR_BUILD_SIMD=1` 会在 Fast 解释器运行时 `unsupported opcode`；GC 必须
> include WAMR 的 `iwasm_gc.cmake`、把 GC 源加入清单，并给宿主也定义
> `WASM_ENABLE_GC=1`。`src/wasm_host.cpp` 补齐了 GC 类型节预扫描（struct/array/
> sub/rec）与 GC table 的函数引用对象读写。验收页 `tests/wasm_simd.html`
> 10/0（i32x4、v128 内存、f32x4、shift、splat）、`tests/wasm_gc.html` 5/0
> （struct.new/get、struct.set/get、array.new/get、ref.i31/i31.get_s）；旧
> `wasm_host` 17/0 与 `wasm_host_ext` 31/0 在 SIMD+GC 下无回归。交付 exe
> `11,193,870` 字节（strip 后），便携包 `5,334,524` 字节；详见
> `ARCHITECTURE.md` §8.97。
>
> **阶段22 第一片已落地：文件下载闭环**。`miniEle.download(url, defaultName)`
> 走独立的 WinHTTP 流式入口（64 KiB 块写盘，512 MB 硬上限），不再受 `fetch`
> 8 MB 响应体上限约束；支持 `Content-Disposition` 的 `filename` / `filename*`、
> 302 跟随、本地文件复制、404 明确 reject、取消返回 `null`。标准
> `<a download>` 由 document 捕获监听器拦截并转成同一个入口。验收页
> `tests/download.html` 9/0（含 12 MiB 流式用例），包内 exe 同页 9/0；
> 四页 WASM 10/0、5/0、17/0、31/0 无回归，`--selftest-ui` 全过。详见
> `ARCHITECTURE.md` §8.98。
>
> **阶段23 第一片已落地：DevTools 控制台最小闭环**。页面 `console.log/info/
> warn/error` 与六类未捕获异常（脚本/模块、未处理 Promise 拒绝、QuickJS 异步
> 任务、rAF 与 setTimeout 回调、事件监听器、on-handler）写进宿主环形缓冲
> （600 行、单行 2000 字节），`--dump-log` 无头导出，F12 打开底部 Clay 抽屉、
> 滚轮翻页、Esc 关闭；抽屉吃掉命中不让页面收到，打开时关掉 blit-scroll 以免搬
> 走像素。开源 `chrome-devtools-frontend` 只提供前端壳，后端 CDP 要 QuickJS
> 调试器（发布版没有），所以这一片自建只读出口。验收页
> `tests/devtools_log.html` 6 条、`tests/devtools_scroll.html` 121 行，
> `--selftest-ui` 49 → 59 项；四页 WASM 与下载页 9/0 无回归。详见
> `ARCHITECTURE.md` §8.99。
>
> **阶段24 已落地：Eruda 3.4.3 接管 F12**。`assets/eruda.js`（499,928 字节，
> SHA256 `332F95B1…`）经 objcopy 内嵌进 exe，`--devtools` 可离屏直开，窗口里按
> F12 注入并打开面板；`page_devtools_show/hide/toggle` 三个入口，首次注入不再
> 翻转可见性。为让面板真的点得动，引擎补了两块：`Node` 的 nodeType /
> `DOCUMENT_POSITION_*` 常量（构造器静态侧 + `Element.prototype` 实例侧），以及
> vendored litehtml 的 **`pointer-events`** 端到端支持（`auto`/`none`/`all`，
> `none` 只屏蔽自身、后代写 `all` 仍可点）。阶段23 的 Clay 抽屉挪到
> **Ctrl+Shift+D**。验收：离屏 console 4 条、elements 树展开到 6 个节点；
> 窗口态 8 个 tab 逐一点开（network/resources/sources/info/snippets/settings
> 都有内容）；三页语料 Vue 4/0、React 11/0、pure-admin 登录页无回归
> （阶段25 复测 Vue 已涨到 **10/0**，页内 smoke 项数随能力补齐而增加）。详见
> `ARCHITECTURE.md` §8.100。
>
> **阶段25 已落地：`@font-face` + WOFF1 → sfnt（puff）**。litehtml 完全不认
> `@font-face`，内联 `<style>` 又不走 `import_css`，所以扫描点放在
> `lexbor_bridge.cpp` 的 `tag=="style"` 分支；Eruda 的九个图标字体全是内联
> `data:` URI 的 **WOFF1**，用 **puff 2.3**（`deps/puff`，zlib 许可，Mark Adler，
> 37,891 字节）解 deflate 后重拼 sfnt 交给 stb_truetype。展开三角从 6px tofu 变成
> **12×16 真字形**，窗口里 F12 → elements → 点箭头能逐层展开
> （`html` → `head`/`body` → `meta`/`title`/`style`、`h1`/`div.card`/`script`）。
> 边界：只支持内联 `data:` 的 ttf/otf/woff1，**外部 `url()` 与 woff2 不支持**；
> 树的**方向键**上游就没有（Eruda 的 `luna-dom-viewer` 源码里没有 `ArrowRight`），
> 只能点箭头。详见 `ARCHITECTURE.md` §8.101。
>
> **阶段26 已落地：network 面板的数据源**。面板自己不 hook 请求——eruda 的 network
> 插件只 `domain("Network").enable()` 再订阅 5 个事件，真正 hook 的是内嵌 **chobitsu**
> 的 `Network.enable()`（patch `XMLHttpRequest` / `fetch` / `WebSocket`）。所以补的是引擎
> 表面：`<a>` 的 8 个 URL 拆解 getter（`protocol/host/pathname/search/hash/origin`…，
> 修之前全 undefined，chobitsu 拼出 `undefined//undefined…`）、`Headers.forEach`/`has`
> （修之前 fetch 的 `.then` 里 `TypeError: not a function`）、XHR 的 `readyState 2/3`
> （修之前 `1→4` 一步到位、`responseReceivedExtraInfo` 永不触发）、`Response.type/redirected`，
> 外加 `location.href` 补成绝对路径（`page_url` 先 `_fullpath()`）。
> 窗口里 F12 → network tab 能看到 `net_panel.json GET 200 json 92 51ms` 这样的真行。
> 边界：请求头仍是 `Empty`（chobitsu 读 `request.headers`，我们没回填）、`size` 是
> content-length/文本长度估算、`--hash` 不是 eruda 能力（"`--hash elements` 有效"是
> 测试页自己判 hash 再点 tab）。详见 `ARCHITECTURE.md` §8.102。
>
> **阶段27 已落地：崩溃诊断**。`SetUnhandledExceptionFilter` + `MiniDumpWriteDump`：任何
> 线程的未处理异常都会落 `%LOCALAPPDATA%\mini-ele\crash\crash-<时间>-<pid>.txt`（时间 /
> 进程 / 命令行 / 存活秒 / **阶段** / 异常代码 / 故障读·写·执行地址 / 主模块基址 /
> 16 个寄存器 / `StackWalk64` 调用栈）与同名 `.dmp`，并写 `pending.txt`；下次启动在
> stderr 与控制台缓冲里提示一次（窗口态另弹原生对话框，"是"直接打开报告目录），
> `--crash-last` 打印全文、`--crash-ack` 标记已读。exe 本身不带符号表，构建时用
> `-Wl,-Map` 产出 `build/mini-ele.map`（只留构建目录、**不进包**），
> `tools\crash_symbolize.ps1` 把报告里的 `mini-ele.exe+0x偏移` 翻成函数名 + 源文件。
> 边界：dump 是 `MiniDumpNormal`（线程栈 + 模块，不含堆内存）、只覆盖进程级崩溃
> （JS 异常仍归 Eruda）。详见 `ARCHITECTURE.md` §8.103。
>
> **阶段28 已落地：运行期日志落盘**。`console.*` 与未捕获异常在写内存环形缓冲的同一步
> 落 `%LOCALAPPDATA%\mini-ele\logs\mini-ele.log`：一行一条
> `YYYY-MM-DD HH:MM:SS.mmm [console:N] 文本`（异常栈的换行折成 ` ↵ `），
> 超过 1 MiB 滚动成 `mini-ele.1.log` / `mini-ele.2.log`（只留两份旧的），每条 flush。
> `--log-path` 打印路径；崩溃报告多一行 `日志文件:`，把"现场"和"历史"连起来。
> 边界：不按天切分、不压缩、不做远程上报；只记 console/异常通道，宿主的
> `[net]账本` 这类 stderr 诊断行不进文件。详见 `ARCHITECTURE.md` §8.104。
>
> **阶段29 已落地：`sources` 面板能取源码**。根因是宿主把 `location.href` 喂成了**目录**
> （`file:///…/tests/`），而 Eruda 的 `_renderDef` 用 `ajax` GET `location.href` 取源码。
> 新增 `page_options.document_url`：目录（相对资源 / 锚点 / storage 身份 / 脚本基址）
> 与文档 URL 分开，`main.c` 用 `_fullpath` 拼 `file:///C:/dir/page.html`，
> `location.href` 优先走新钩子、拿不到就退回目录（旧行为不变）。面板里的
> `Sorry, unable to fetch source code:(` 消失，整页源码铺满（行号 1 到最后一行）。
> 长文件也能源码滚动阅读：本页 160 行时内部 `.luna-text-viewer` 的
> `scrollHeight=2208`、写 `scrollTop=400` 回读 400。之前记的“只铺首屏几行、
> `scrollTop` 不生效”已证伪——那是用 `eruda.get('sources').show()` 切面板时
> console 没被隐藏、两面板叠在一起盖住的假象；真实点 tab 走
> `DevTools.showTool()`，会先收起其它 active tool。详见 `ARCHITECTURE.md` §8.105。
>
> **阶段30 第一片已落地：`location` 的分段字段**。`pathname` / `search` / `hash` 不再写死，
> `src/js_dom.cpp` 的 `split_document_url()` 按 `#` → `?` → `scheme://authority` 切文档 URL；
> file URL 的 `origin=file://`、`pathname=/C:/…`，http(s) 另给 `host/hostname/port`。
> 文档 URL 自带 `#…` 且没给 `--hash` 时作为初始 hash。验证：`tests/s30_location.html`
> 八字段与 `new URL()` 对照一致；`--hash "#/x"` 回读 `#/x`。不做百分号解码与 `..` 归一。
> 详见 `ARCHITECTURE.md` §8.106。
>
> **阶段31 已落地：Network 详情闭环**。POST 的 `data`、请求头、响应头、响应体
> 在详情面板里都有；`src/js_dom.cpp` 把 `Response.headers.forEach` 与
> XHR `getAllResponseHeaders()` 的头名改成小写（Fetch 规范），eruda 按
> `resHeaders["content-type"]` 判类型，Type 列不再空着。探针
> `tests/s30_net_post.html` + `tools/net_echo.py`（127.0.0.1:18765）实测：
> XHR/fetch 各发一次 POST，账本 `data` 是原文、`resTxt` 是回显全文；
> 点真实表格行能选中并展开详情。页面加载期（注入前）的请求仍不在表里，
> Size 也不是网络层真实字节数。详见 `ARCHITECTURE.md` §8.107。
>
> **阶段32 已落地：eruda 初始化期 MutationObserver 报错复核**。阶段24 起
> ADMISSION 挂着的 `cannot read property 'get' of undefined` 在当前构建上
> 8 个场景（简单页 4 个 settle 点、net_panel、sources、async_observe、
> React / pure-admin 语料、隐藏窗口态、hide/show 各两次）**0 命中**，旧口径
> 已过期。`mut_flush()` 的回调异常不再只写 stderr，改为带 stack 进 eruda
> console 并落运行日志，复发时能看到完整现场。详见 `ARCHITECTURE.md` §8.108。
>
> **阶段33 已落地：`location` / `history` 真栈**。`history.pushState/replaceState`
> 不再只写 `state`，而是维护地址栈并同步 `location.href/pathname/search/hash`；
> `back/forward/go` 回到对应条目并派发 `popstate`，hash 变化时再派
> `hashchange`（带 `oldURL/newURL`）。`location.assign/replace` 走同一套，
> `href/search/hash` 都成了可写访问器；阶段33 时跨文档整页导航与 `reload()`
> 仍在 console 报明原因，阶段34 已把这两条补成真导航。`popstate/hashchange` 是
> 同步派发（浏览器是任务队列）。探针 `tests/s33_history.html` 全链路通过，
> 详见 `ARCHITECTURE.md` §8.109。
>
> **阶段34 已落地：锚点 + 跨文档 + reload**。`<a href>` 点击改由 JS 层解析
> 地址：同文档走 history/hashchange，跨文档把意图交给宿主，主循环下一帧用
> F5/Ctrl+O 同一条 `page_destroy → load_page_doc → page_create` 重建，新文档的
> `location` 保留 `?query#hash`；`location.reload()` 走 `request_reload`，重读
> 当前 `location.href`（不回到启动参数）。`--hash` 只作用于启动第一页。探针
> `tests/s34_nav_a.html` / `s34_nav_b.html` 真窗口通过，详见 `ARCHITECTURE.md` §8.110。
> **阶段35 已落地：跨文档后退栈**。`history.back/forward/go` 先走本页栈，
> 越界把 delta 交给宿主；每个标签一条最多 16 条的文档 URL 栈，`assign` 压栈、
> `replace` 替换当前并截断前进、`reload` 只替换当前条；跨文档跳转由主循环重建，
> 新文档脚本执行前就能拿到正确的 `history.length`。同文档 `pushState/hash` 的 URL
> 回写当前条，退回本页时 URL 不丢；旧文档 `history.state` 随引擎销毁。顺带修了
> F5 重载丢 `?query#hash`。探针 `tests/s35_doc_a/b/c.html` 真窗口通过，详见
> `ARCHITECTURE.md` §8.111。
> **阶段36 已落地：`target=_blank` 同进程新标签**。`<a target="_blank">` 只把意图交给宿主，
> 页面层记 `pending_new_tab`，主循环在活动标签右侧插一个空白标签并切过去；目标 URL
> 写进唯一的载入槽，下一帧由 `page_destroy → load_page_doc → page_create` 重建。
> 新标签 `hist_count` 从 0 起步、首载按 1 条文档入栈，所以 `history.length=1`，
> 与旧标签的文档栈完全独立。新标签一律按 `noopener` 处理，`window.opener` 显式固定
> `null`。只认本地 `file:///`；`http(s)` 目标报不支持。`window.open` 仍是独立进程窗口。
> 探针 `tests/s36_doc_a/b/c.html` 真窗口通过，详见 `ARCHITECTURE.md` §8.112。
> **阶段37 已落地：HTTP(S) 顶层文档**。`--html`、`location.assign/href`、文档历史跳转
> 和 `target="_blank"` 现在都接受 `http(s)`；主循环用 WinHTTP 取文档字节，
> `document_url` 保留完整 URL，`base_dir` 折成 URL 目录。外链 `<link rel=stylesheet>` /
> `@import`、经典 `<script src>`、相对 `<img>` 与 `fetch()` 都按该 URL 目录取；重定向后的
> 最终 URL、非 UTF-8 文档与 cookie / 鉴权当时都未接，后两项中的 URL 与 charset 已在
> 阶段38 补上。探针 `tests/s37_http.html`、
> `s37_http_b.html` 真窗口通过，详见 `ARCHITECTURE.md` §8.113。
> **阶段38 已落地：HTTP 文档元数据**。WinHTTP 交回重定向后的最终 URL，主循环用它
> 覆盖 `location.href` 与相对资源基准；`Content-Type` 的 charset 优先，其次扫文档前
> 4 KB 的 `<meta charset>`，GBK / GB2312 / GB18030 / Big5 / Shift_JIS / EUC-KR /
> Windows-1252 统一转 UTF-8 后再交给 Lexbor。探针 `tests/s38_server.py`：`old/`
> 302 到 `new/` 后相对 CSS/图片/fetch 仍按 `new/` 取；GBK 响应头与 GBK meta 两页
> 中文标题、正文均正常。详见 `ARCHITECTURE.md` §8.114。
> **阶段39 已落地：`light-dark()` 与 `color-scheme` 默认色**。litehtml 的颜色解析
> 入口认 `light-dark(a, b)`，按系统明暗选分支；同时修掉 `color-scheme: light dark`
> 被解析成紧凑串 `lightdark` 后误判成"深色主题"、把默认正文色给成白色的问题。
> `https://example.com/` 从白字白底恢复为浅底黑字。探针
> `tests/s39_lightdark.html` 离屏与 1000×720 真窗口都通过；深色分支尚未在本机
> （系统浅色主题）实测。详见 `ARCHITECTURE.md` §8.115。
> **阶段40 已落地：HTTP cookie / 会话**。WinHTTP 从“每个请求 Open 一次”改为
> 进程级共享 session，`Set-Cookie`、302 链中间响应和后续资源请求共用同一个
> cookie jar；下载也共用该 session。验收：`/s40_cookie.html` 的图片请求自动带
> `sid=abc123`；`/s40_redir` 的 302 链依次带 `hop=one`、`hop2=two; hop=one`，
> 最终页正文显示 `Cookie: hop2=two; hop=one`，真窗口 1000×720 同样通过。
> `document.cookie` 仍是页面 JS 的独立内存表，与 WinHTTP jar 不互通；cookie 不跨
> 进程持久化。详见 `ARCHITECTURE.md` §8.116。
>
> CSS 解析与选择器仍然由 litehtml 负责，Lexbor 提供可变 DOM（见 `ARCHITECTURE.md` §2.3、§2.6），并作为**事件监听器的宿主**
> （监听器按 Lexbor 节点存，见 `ARCHITECTURE.md` §2.7）。
> 因为脚本需要可变 DOM，gumbo 路径下**不执行脚本**（会打印一行说明）。

**明确不用的东西**（决策记录见 `ARCHITECTURE.md`）：Chromium、系统 WebView、Skia、Blend2D、Cairo、NanoVG、tiny-skia、LVGL、CEF。

---

## 目录结构

```
mini-ele/
├── README.md               # 本文件：项目说明 + 构建方法
├── ARCHITECTURE.md         # 架构分层、渲染管线、选型决策记录
├── RULES.md                # 【规矩】硬约定与红线，改代码前必读
├── ROADMAP.md              # 阶段计划、验收标准、进度
├── index.html              # 基线自检页（无脚本，阶段1/2 回归用）
├── tests/
│   ├── script.html         # 阶段3 验收页（内联脚本改颜色 / 改文字）
│   ├── events.html         # 阶段4 验收页（点击回调 / :hover / 冒泡 / 长页滚动）
│   ├── js_gap.html         # 阶段7 验收页（定时器 / scrollTop / wheel / removeEventListener，也用于阶段8 局部重绘）
│   ├── raf_only.html       # 阶段8 对照页（rAF 每帧回调、一次不写 DOM，用来把"重建导致的增长"与循环分开）
│   ├── overflow.html       # 阶段9 验收页（420x220 overflow:auto 容器 20 行彩条 + 20 个"页面段"，用来区分"容器吃掉"与"整页在滚"）
│   ├── scroll_top.html     # 阶段10 验收页（容器 scroll 事件 + 元素级 scrollTop 读写：标题条两行读数、`滚到 300` 按钮、document 计数对照）
│   ├── geometry.html       # 阶段11 验收页（元素几何：标题条三行读数 client/scroll/offset、8px 进度条宽度 = scrollTop/(scrollHeight-clientHeight)、`滚到一半` 按钮 + 回读行）
│   ├── keyboard.html       # 阶段12 验收页（键盘事件：最近按键 + keyCode / 修饰键 / 按下·抬起计数 / Enter 的 preventDefault 计数 / 34px 大字符 / 最近 8 次历史）
│   ├── focus.html          # 阶段12 第二片验收页（焦点链：activeElement / 最近事件 / focus·blur 计数 / keydown 目标 / 焦点元素变蓝底）
│   ├── input.html          # 阶段12 第三片验收页（两个 input：值 / 光标 / input·change 计数 / 末尾光标线）
│   ├── storage.html        # 阶段13 第一片验收页（localStorage：读写/覆盖/删除/length/key/转义/64 KB 上限/落盘）
│   ├── fetch.html          # 阶段13 第二片验收页（fetch：本地文件 200 / content-type / http 200 / POST / file:// / 缺文件 reject / json / text）
│   ├── storage_events.html # 阶段13 第三片验收页（sessionStorage 只在本窗口 / localStorage 每秒心跳 / 收到别的窗口的 storage 事件日志）
│   ├── canvas.html         # 阶段14 验收页（四卡片：基础图形 / rAF 动画 / 变换裁剪拼贴 / 像素读写与文本度量 + 隐藏源画布）
│   ├── title.html          # 阶段15 第一片验收页（三个按钮改 document.title + 十段长页：滚到中间按 F5 验位置保持）
│   ├── blit.html           # 阶段15 第二片验收页（12 段 150px 彩块、2410px 高、无脚本：滚动时验"搬像素 + 补条"）
│   ├── text.html           # 阶段16 第一片验收页（Unicode / IME：`#ti` 初值"你好ab"、四行读数"值 / 光标（码点）/ 值长度 / input·change 计数"）
│   ├── select.html         # 阶段16 第二片验收页（点选落点 / 选区：`#ti` 初值"你好abcdef"、五行读数"值 / 选区码点 / 光标码点 / input 次数 / 拖动次数"，首帧就 `setSelectionRange(6,8)` 亮出选区；F3=`select()`、F6/F7 换值改选区）
│   ├── script_src.html     # 阶段17 第一片验收页（外链 `<script src>`：三段脚本按顺序跑——外链 / 内联（读外链设的全局）/ `type="module"`）
│   ├── script_src_lib.js   # 上一条的外链脚本（改 `#r1` + 设 `globalThis.__s17`）
│   ├── dom_core.html       # 阶段17 第二片验收页（Vue 3 IIFE（global）构建挂载 + 按状态增删 + 纯 DOM API 读数）
│   ├── click_probe.html    # 上一条的旁证：mousedown / mouseup / click 的 target 到底是谁（验命中测试）
│   ├── vendor/vue.global.prod.js  # 上一条用的 Vue 3.5.13 IIFE（global）构建（157,924 字节，原样保存，只为验收）
│   ├── esm_vue.html        # 阶段17 第三片验收页（`<script type="module">`：import 本地 ESM 版 Vue + 链式相对 import，挂载后 push 一项读 patch 结果）
│   ├── esm_fail.html       # 上一条的失败路径：裸模块名 / 文件不存在 / 网络模块，三条各给一条中文报错且不影响其它脚本
│   ├── vendor/vue.esm-browser.prod.js # 上一条用的 Vue 3.5.13 bundled ESM（162,653 字节，自带依赖、只有尾部 `export{…}`）
│   ├── vendor/esm_lib.js   # 第三片验收用的第一层模块（命名导出 + `export … from` 再导出一层）
│   ├── vendor/esm_lib2.js  # 上一条的链式依赖（`deep = 42`）
│   ├── query_geometry.html # 阶段17 第四片验收页（选择器 17 项断言 + rect / scrollIntoView 读数 + 容器滚动口径 + 失败路径）
│   ├── inline_hit.html     # 上一条的旁证：`<li>` 里的行内 `<button>` + 一块 `#ff00ff` 校准块（把页面坐标换算成屏幕坐标，验"行内小按钮能否命中"）
│   ├── attrs.html          # 阶段17 第五片验收页（48 项断言：属性存在性/空值、classList 活视图、dataset Proxy、outerHTML 读写与转义、insertAdjacent 四位置）
│   ├── async_observe.html  # 阶段17 第六片验收页（37 项断言：queueMicrotask / MutationObserver 三类记录与 oldValue / CustomEvent 冒泡·取消·停播）
│   ├── modern_api.html     # 阶段17 第七片验收页（39 项断言：elementFromPoint / window 滚动 / NamedNodeMap / insertAdjacentElement / template 序列化 / import map + 动态 import）
│   ├── modern_mod.js       # 阶段17 第七片被 import map 指到的模块（静态与动态 import 共用同一实例）
│   ├── modern_api2.html   # 阶段17 第八片验收页（26 项断言：elementsFromPoint / caretPositionFromPoint / classList 迭代 / tagName 大写 / import scopes）
│   ├── net_api.html        # 阶段17 第九片验收页（12 项断言：网络经典脚本 / 网络模块相对 import / classList 错误 / offsetParent + getClientRects）
│   ├── net_classic.js      # 上一条由 http://127.0.0.1:8000 供出的经典脚本
│   ├── net_mod.js          # 上一条的网络模块（内部 import "./net_mod_dep.js"）
│   ├── net_mod_dep.js      # 上一条的相对依赖（验证 URL 相对解析）
│   ├── computed_api.html   # 阶段17 第十片验收页（28 项断言：计算样式各字段 / 驼峰与 getPropertyValue / 内联 style 立即生效 / 快照语义 / 不支持项的空串与初始值）
│   ├── range_api.html      # 阶段17 第十一片验收页（34 项断言：Range 边界/文本/删除/插入/克隆/比较 + Selection 单例与选区容器）
│   ├── contenteditable_api.html # 阶段17 第十二片验收页（20 项断言：contentEditable 访问器 / 布尔属性 / maxlength·tabIndex / Range 选 contenteditable）
│   ├── observers_api.html  # 阶段17 第十三片验收页（20 项断言：ResizeObserver 尺寸与去重 / IntersectionObserver 视口内·视口外·rootMargin·threshold）
│   ├── webcomponents_api.html # 阶段17 第十四·十五片验收页（34 项断言：自定义元素升级与生命周期 / Shadow DOM / whenDefined / tabIndex 写入）
│   ├── wasm_host.html      # 阶段19 验收页（17 项：validate / Module / Instance / 导出函数·内存 / 函数导入 / async）
│   ├── wasm_host_ext.html  # 阶段20 验收页（31 项：独立 Memory/Table/Global、memory/table/global 导入、data 段、call_indirect、streaming）
│   ├── wasm_simd.html      # 阶段21 验收页（10 项：i32x4 / v128 内存 / f32x4 / shift / splat）
│   ├── wasm_gc.html        # 阶段21 验收页（5 项：struct.new/get、struct.set/get、array.new/get、ref.i31/i31.get_s）
│   ├── download.html       # 阶段22 验收页（9 项：流式/头文件名 filename 与 filename*/本地复制/12MiB/404/302/&lt;a download&gt;）
│   ├── devtools_log.html    # 阶段23 控制台验收页（4 条 console + Promise 拒绝 + setTimeout 抛错）
│   ├── devtools_scroll.html # 阶段23 抽屉滚轮验收页（120 条 + 1 条 error）
│   ├── eruda.html           # 阶段24 验收页（不自己引 eruda；三层 DOM + 4 条异步日志 + 按钮日志 + #elements 取证脚本）
│   ├── download_server.py  # 阶段22 本地 HTTP 验收服务（GET /plain /named /named-star /big /redirect /missing）
│   ├── add.wasm            # 上一条 streaming 用的 41 字节模块（add(a,b) -> a+b）
│   ├── sub/
│   │   └── scope_parent.js  # 阶段17 第八片：放在子目录里的模块，裸名 "scoped" 由 scopes["./sub/"] 命中
│   └── fetch_data.json     # 上一条的本地数据源（{"n":7,"s":"ok","arr":[1,2,3],"cn":"中文也要能取"}）
├── build.ps1               # 一键构建脚本（MinGW + CMake）
├── CMakeLists.txt
├── src/
│   ├── main.c              # 入口：SDL 窗口 + 主循环 + 帧缓冲
│   ├── page.h              # 页面抽象层对外 C 接口
│   ├── page_litehtml.cpp   # litehtml 适配器（C++），实现 document_container
│   ├── lexbor_bridge.h/.cpp# Lexbor 解析 + DOM→litehtml 树（阶段2）
│   ├── js_dom.h/.cpp       # QuickJS 运行时 + document/element/style 绑定（阶段3）
│   ├── ui_shell.h/.c       # Clay 原生外壳：顶栏 / 菜单 / 下拉面板（阶段5，纯 C，不认识页面层）
│   ├── tray.h/.c           # 托盘：独立线程 + 隐藏窗口 + Shell_NotifyIcon（阶段5 收尾）
│   ├── tray_icon.h/.c      # 托盘图标自绘：归一化形状 + 4×4 超采样 + 真 ICO 容器（阶段15 第四片，纯 C、不认识 Win32）
│   ├── canvas_host.h/.cpp  # canvas 宿主层：canvas_ity 实例注册表 + 懒读像素 + 字体（阶段14）
│   ├── render_olive.c      # olive.c + stb 绘制实现（C）
│   └── render_olive.h
├── assets/
│   └── fonts/              # 放 ttf 字体
└── deps/                   # 第三方源码：大件走 git 子模块，小件以文件入库
    ├── olive.c/            # 子模块 → tsoding/olive.c
    ├── litehtml/           # 子模块 → litehtml/litehtml
    ├── lexbor/             # 子模块 → lexbor/lexbor
    ├── quickjs/            # 子模块 → quickjs-ng/quickjs
    ├── SDL3/               # 子模块 → libsdl-org/SDL
    ├── clay/               # 子模块 → nicbarker/clay
    ├── stb/                # 文件入库：只用 3 个头文件（上游同提交凑不齐，见 deps/VERSIONS.md）
    └── canvas_ity/         # 文件入库：单个 canvas_ity.hpp（ISC），只 include 不改
```

`codeblocks-25.03mingw-nosetup/` 目录里是本机工具链（MinGW + CMake + Ninja），**属于外部环境，不是项目源码**。

6 个子模块各自钉在「整棵树与验收时的 vendored 副本逐文件一致」的提交上（SHA 见 `deps/VERSIONS.md`）。
首次拿到仓库或换机器时，先拉子模块：

```powershell
$env:PATH = "C:\Program Files\Git\cmd;" + $env:PATH   # git 不在 PATH
git submodule update --init --recursive
```

---

## 构建

本机没有独立的 cmake / gcc，工具链在 Code::Blocks 包里：

```
C:\Users\LyuRongjian\Projects\mini-ele\codeblocks-25.03mingw-nosetup\MinGW\bin
```

内含：`g++.exe` 14.2.0 (x86_64-w64-mingw32, UCRT, posix, seh)、`cmake.exe`、`ninja.exe`、`mingw32-make.exe`。

```powershell
# 一键构建（脚本自己会设置 PATH）
.\build.ps1

# 运行
.\build\mini-ele.exe
```

常用验收命令（都在 `build\` 目录下跑）：

```powershell
# 基线图（hash 必须还是 E4BD404D…2C0B3D）
.\mini-ele.exe --html ..\index.html --dump frame.png --width 900 --height 1700
# 阶段5：把 Clay 外壳叠进导出图（--ui-panel 0 文件 / 1 视图 / 2 关于）
.\mini-ele.exe --html ..\tests\events.html --dump stage5_panel.png --width 900 --height 700 --ui --ui-panel 1
# 离屏 dump 前先让定时器跑一段假时钟（每 50 ms 一步；不给就是 0，只画首帧）
.\mini-ele.exe --html ..\tests\corpus\vue-admin\dist\index.html --dump stage17o_corpus.png --width 1100 --height 1000 --settle 9000
# 阶段4.5 起的局部重绘等价性自检（阶段15 第二片起九页：events 483 / js_gap 482 / scroll_top 479 / geometry 479 / keyboard 479 / focus 479 / input 479 / storage 479 / blit 480 用例，必须"不一致 0 个"；九页都要跑）
.\mini-ele.exe --html ..\tests\events.html --selftest-dirty --width 900 --height 700
.\mini-ele.exe --html ..\tests\js_gap.html --selftest-dirty --width 900 --height 700
.\mini-ele.exe --html ..\tests\overflow.html --selftest-dirty --width 900 --height 700
.\mini-ele.exe --html ..\tests\scroll_top.html --selftest-dirty --width 900 --height 700
.\mini-ele.exe --html ..\tests\geometry.html --selftest-dirty --width 900 --height 700
.\mini-ele.exe --html ..\tests\keyboard.html --selftest-dirty --width 900 --height 700
.\mini-ele.exe --html ..\tests\focus.html --selftest-dirty --width 900 --height 700
.\mini-ele.exe --html ..\tests\input.html --selftest-dirty --width 900 --height 700
.\mini-ele.exe --html ..\tests\storage.html --selftest-dirty --width 900 --height 700
.\mini-ele.exe --html ..\tests\blit.html --selftest-dirty --width 900 --height 700
# 外壳自检（事件路由 / 脏区 / 命中 / 面板对齐 / 动作行 / 标签条 / 面板条带脏区，不需要窗口；阶段15 第四片起 49 项）
.\mini-ele.exe --selftest-ui --width 900 --height 700
# 阶段5 托盘自检（逐字段验自绘 ICO（4 张条目 + DIB 头 + 像素取样）→ 建 HICON → 真 Shell_NotifyIcon 注册一次再撤掉，顺带落盘 build\mini-ele.ico）
.\mini-ele.exe --selftest-tray
# 阶段7 起 JS 能力自检（scrollTop / wheel / 定时器 / removeEventListener / 容器 scroll 事件 / 元素级 scrollTop / 元素几何 / 键盘事件 / 输入框编辑 / localStorage / fetch / canvas / `document.title` / Unicode·IME 输入 / 点击聚焦·点选落点·选区，阶段16 第二片起 **166 项**）
.\mini-ele.exe --selftest-js --width 400 --height 300
# 阶段15 第三片 多标签自检（建 / 中间插入顺移 / 删活动位 / 删前面位 / 删空 / 读盘插成标签 / 满 6 拒插，不需要窗口、不需要 --html）
.\mini-ele.exe --selftest-tabs
# 拖拽通路的可重复证据：往事件队列压一条 SDL_EVENT_DROP_FILE（真 OS 手拖需人工做一次）
.\mini-ele.exe --html ..\tests\title.html --test-drop ..\tests\blit.html
# 内存诊断（不需窗口）：推 1200 次 tick / 纯重建 3000 次，每 200 帧打一行 JS 堆与工作集
.\mini-ele.exe --html ..\tests\js_gap.html --churn 1200 --width 900 --height 700
.\mini-ele.exe --html ..\tests\js_gap.html --bench-only 3000 --width 900 --height 700   # 只建树
.\mini-ele.exe --html ..\tests\js_gap.html --bench 3000 --width 900 --height 700        # 建树 + render
```

手动构建等价于：

```powershell
$env:PATH = "C:\Users\LyuRongjian\Projects\mini-ele\codeblocks-25.03mingw-nosetup\MinGW\bin;" + $env:PATH
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

---

## 当前状态

| 阶段 | 内容 | 状态 |
| --- | --- | --- |
| 0 | 文档 + 骨架 + 构建脚本 | ✅ 已完成 |
| 1 | litehtml 自带解析器 + olive.c 渲染静态页面 | ✅ 已完成（首帧验收通过） |
| 2 | DOM 后端换成 Lexbor | ✅ 已完成（与 gumbo 出图逐字节相同） |
| 3 | QuickJS 接入 + DOM 绑定 | ✅ 已完成（`getElementById("x").style.color="red"` 截图变红） |
| 4 | 鼠标事件 / 命中测试 / addEventListener / 文档滚动 | ✅ 已完成（点击回调、冒泡、`:hover`、光标切换、滚轮、拖边框重排均已实跑） |
| 4.5 | 脏矩形局部重绘 + motion 事件合并 | ✅ 已完成（470 用例与整屏重绘逐像素全等） |
| 5 | Clay 做原生外壳（菜单、托盘） | ✅ 已完成（菜单条 + 三块下拉面板跟随被点项对齐 + 托盘图标 + **窗口态肉眼复核**；阶段15 第四片补齐两项遗留：菜单开合只脏"顶栏 ∪ 上一帧面板"条带、托盘图标自绘 `.ico`；`--selftest-ui` 49 项、`--selftest-tray` 均通过） |
| 6 | 外壳接线：面板动作 / 快捷键 / 标题 / 关窗退托盘 | ✅ 已完成（打开本地 HTML（Ctrl+O）/ 重新载入（F5）/ 退出（Ctrl+Q）三行接真实功能；标题跟随 `<title>`；点 X 退到托盘、进程不退；`--selftest-ui` 增到 33 项） |
| 7 | JS 能力补齐：`scrollTop` 读写 / `wheel` 投 JS / `setTimeout`·`requestAnimationFrame` / `removeEventListener` / `document.addEventListener` / `document.scrollingElement` | ✅ 已完成（新增 `--selftest-js` 16 项；窗口态实点悬停变色、点击滚动到 600、滚轮投 JS 与 `preventDefault`、三次后自动摘监听、顶栏面板常开不消失） |
| 8 | 重建之后只重画变了的盒子（快照 diff + 子树并集 + 去伪脏 + 日志限流） | ✅ 已完成（`--selftest-dirty` 473 用例 0 不一致；`js_gap.html` 每次重建的脏区从 630,000 px 降到 2,618 px；窗口态实测 192~208x22，日志同长度运行从 1839 行降到 54 行） |
| 8 收尾 | 修掉"重建一次漏一块"（Lexbor 文本读取改零分配） | ✅ 已完成（`lexbor_node_text()` 替换 9 处 `lxb_dom_node_text_content`；PiP 真窗口 220 秒 / 4,288 次重建内存 78.19 → 78.48 MB 全平，改前同口径 3 分钟 85 → 117 MB） |
| 9 | 容器级滚动（`overflow: auto / scroll`） | ✅ 已完成（滚轮先问 litehtml 的 `on_scroll()`，容器吃掉就只脏容器盒子 `424x224`（94,976 px ≈ 15.1%）；`--selftest-dirty` 474 用例 0 不一致、容器吃掉 4 次 / 容器没动 0 次；PiP 窗口态三项复核） |
| 10 | 补完容器滚动的 JS 侧（`scroll` 事件 + 元素级 `scrollTop/scrollLeft` 读写） | ✅ 已完成（`--selftest-js` 16 → **31 项**全通过；容器 `scroll` 只投给容器、不冒泡到 document，整页滚动才到 document；JS 写 `scrollTop` 生效并回读、写也派发事件、`overflow:hidden` 写无效；顺手修掉两个真 bug——重建丢容器滚动位置、容器滚完没重拍快照导致退整屏；PiP 窗口态五态复核） |
| 11 | 元素几何：`clientWidth/Height`、`scrollWidth/Height`、`offsetLeft/Top/Width/Height` | ✅ 已完成（`--selftest-js` 31 → **38 项**全通过；`scrollHeight` 用"`v_scroll(1<<24)` 往返"取 clamp 上界，与 litehtml 同源、无副作用；顺带修正开页顺序——脚本前先 `render()` 一次，否则内联脚本读到的几何全是 0；五页 `--selftest-dirty` 全 0 不一致、四张基线图逐字节未变；PiP 窗口态五态复核 + 进度条按比例驱动） |
| 12 | 键盘与输入（**第一片 keydown/keyup + 第二片焦点链 + 第三片 `<input>` 值与光标**） | 🚧 进行中（已完成：`--selftest-js` 38 → **46 项**全通过；键名/keyCode 按浏览器口径翻译，修饰键与 `repeat` 一并投给 JS；外壳快捷键（F5/Ctrl+O/Ctrl+Q）优先于页面且连 keyup 一起吞；六页 `--selftest-dirty` 全 0 不一致、五张基线图逐字节未变；PiP 窗口态实按 a/b/Shift+c/Enter/1/F3/Backspace/F5 复核。第二片：`--selftest-js` 46 → **64 项**；`document.activeElement`、`focus()`/`blur()`、`focus`/`blur` 事件（不冒泡）、Tab/Shift+Tab 按 DOM 顺序步进并回绕、`Tab` 被 `preventDefault` 就不走；七页 `--selftest-dirty` 全 0 不一致、六张老基线逐字节未变；PiP 窗口态 Tab→A、Tab→B、按 x 目标变 B、Shift+Tab 回 A、Esc 清焦点。第三片：`--selftest-js` 64 → **81 项**；`<input>` 的 `value` / `selectionStart` / `selectionEnd` 读写、光标用引擎补画的 2px 线、打字插入与 Backspace/Delete/←/→/Home/End 默认动作、`input`（冒泡）与 `change`（离开且值变过、在 blur 之前）；八页 `--selftest-dirty` 全 0 不一致、六张老基线逐字节未变；PiP 窗口态实按 x/y/Backspace/Delete/Tab/Shift+Tab+z 复核，并修掉两个真 bug（Tab 离开后光标线残留、小键盘 1~9 全判 Unidentified）。**未做**：选区、密码框、多行 textarea、IME/Unicode 输入、光标闪烁、点选落点定位） |
| 13 | 数据层（**三片全部完成**：localStorage 落盘 / `fetch`+WinHTTP / sessionStorage + `storage` 跨页事件） | ✅ 完成（第一片：①`localStorage` 的 `getItem/setItem/removeItem/clear/key/length` + `window` 别名；格式归 JS 层（`mini-ele-storage 1` 逐行文本 + 三字符转义）、落盘归页面层（`%LOCALAPPDATA%\mini-ele\storage\<base_dir 散列>.dat`，临时文件+原子改名）；上限 64 KB 按序列化字节数整条失败；`--selftest-js` 81 → 92 项全通过。②`fetch` 同步取字节（返回已结算 Promise）+ `Response` 的 `status/ok/statusText/url/headers.text/json`；http(s) 走 WinHTTP（跟随系统代理，静态链接只 +512 字节）、本地路径与 `file:///` 按页面目录解析；超时默认 10 s、响应体上限 8 MB、跟随 301/302；`--selftest-js` 92 → **98 项**全通过；八页 dirty 计数未变、六张老基线逐字节未变；PiP 窗口态读到 `http: status = 200`。体积 9,725,966 → **9,764,366**（+38,400）。③`sessionStorage`（同一套五方法 + 64 KB 口径，不落盘、每个窗口一份）+ `storage` 事件（进程内 `g_engines` 广播 + 跨进程 `storage_stamp` 每 16 帧轮询对差；`key/oldValue/newValue/url/storageArea`，不冒泡，写方不收自己的）+ `setInterval`/`clearInterval` 与 `window.addEventListener` 别名；`--selftest-js` 98 → **109 项**全通过；八页 dirty 计数未变、八张老基线逐字节未变；PiP 双开两实例互收 39 / 57 次。体积 9,764,366 → **9,778,190**（+13,824）。**未做**：`sessionStorage` 的按源配额、`StorageEvent` 构造器与 `onstorage`、`BroadcastChannel`、跨进程写合并（最后写入者赢）、AbortController / 流式 body / FormData / Blob / cookie / 缓存） |
| 14 | canvas 2D（`<canvas>` 位图：路径填充 / 圆弧 / 变换 / 裁剪 / 文字 / 像素读写） | ✅ 已完成（引入 **canvas_ity** 单头（ISC，逐字节拷贝、只 include 不改，R1 未破）+ `src\canvas_host.cpp` 注册表 + `render_blit_rgba` 贴图 + `js_dom` 的 `CanvasRenderingContext2D`（32 方法 / 9 访问器）；`--selftest-js` 109 → **122 项**全通过；八页 `--selftest-dirty` 计数未变、**九张老基线逐字节一致**；PiP 窗口态动画从 `帧 450` 涨到 `帧 4020`，每帧只脏 `420x200`；体积 9,778,190 → **9,919,502**（+141,312，63.08%）。**未做**：渐变 / 阴影 / `globalCompositeOperation` / `Path2D` / `Image` / `toDataURL` / `createPattern` / `setLineDash`，`save/restore` 不回滚 `fillStyle` 字符串，改 `width/height` 属性不重建位图） |
| 15 | 体验打磨（第一片 标题跟随 + 滚动位置保持 / **第二片 blit-scroll + 多矩形脏区** / 第三片 多标签 + 拖拽打开 / 第四片 阶段5 两项遗留） | ✅ 四片全部完成（**第二片已完成**：脏区从"一个 union"改成最多 8 个矩形（互碰才合并，2px 容差，槽满并"增量最小"那块）；整页滚动改为"先按 dy 搬一次像素、只重画露出的一条"（白名单准入：纯滚动脏 / 上次真画过 / 缓冲尺寸一致 / 位移小于可见高 / 无画布待贴；顶栏 `top_inset` 不参与搬运，面板展开则不搬）；滚动后又改 DOM 会自动退回整屏（js_gap 踩出 1248 像素差的教训）。`--selftest-dirty` 九页 **480/483/480×7 全 0 不一致**，新增"多矩形/blit/顶栏 inset"三段；blit 真搬 events 3/4、blit.html 3/4（第 4 个为巨跳回退）；`--selftest-js` 130 OK；九张老基线逐字节一致；PiP 实拍 `搬 60 px + 补条 60 px`、`滚动 600 px`；体积 9,926,158 → **9,937,934**（+11,776，63.18%）。第一片回顾：`document.title` 有了读写访问器（真源改成 DOM 的 `<title>`，写走原地改文本节点）、经 `js_host.set_title` 落到 `page::title`、主循环每帧比对再设窗口标题（**R27 已解除**）；F5 重载同一文件恢复滚动位置（`page_scroll_to`），`Ctrl+O` 换文件从顶上开始；`--selftest-js` 122 → **130 项**全通过；八页 dirty 计数未变、**九张老基线逐字节一致**；PiP 实测标题栏变 `#1`、`滚动 1080 px` 后 F5 仍是 1080；体积 9,919,502 → **9,926,158**（+6,656，63.11%）。**第三片已完成**：`g_dirty` 从文件级全局搬进 `js_engine`（每引擎一份，后台标签改自己的 DOM 不再把前台带脏）+ `js_text_of` 不再回落 `doc_root_node()`；`ui_shell` 加标签条（只在标签 >1 时出现、`UI_TAB_H 26`、上限 6、宽度 clamp 96~190、关闭按钮只画在活动标签上）+ `main.c` 的 `tabs[6]`（活动标签仍由 `page / html / cur_path` 指代，窗口循环里一百多处 `page_*(page, …)` 一行没改）、`Ctrl+T / Ctrl+W / Ctrl+Tab`、`SDL_EVENT_DROP_FILE` 新开标签；新增 `--selftest-tabs`（25 条）与 `--selftest-ui` 标签条 8 条；九页 dirty 全 0 不一致、十张老基线逐字节一致；PiP 实拍 `Ctrl+T` 出标签条 → `Ctrl+Tab` 切回第一页仍 `滚动 180 px` → `Ctrl+W` 关掉后标签条消失；**真窗口第一次按 `Ctrl+W` 毫无反应**（旗子只置不用，已修）；真 OS 拖拽用 CU 合成鼠标事件验不出来，改用 `--test-drop` 压一条 `SDL_EVENT_DROP_FILE` 验通（`拖入的文件已开成新标签（共 2 个）`）；体积 9,937,934 → **9,961,998**（63.34%）。**第四片已完成**（阶段5 两项遗留）：①菜单开合不再整窗重画——面板不透明，展开时下面盖住的是上一帧还干净的页面像素，收起时"被撤销的面板"矩形上一帧量过（`g_panel_*`），所以脏区改成"顶栏（含标签条）∪ 上一帧面板矩形"，用 `g_panel_drawn` 记"上一帧真画过"、`ui_mark_chrome_band()` 算条带、`toggle_panel()` **先标脏再切 `g_open`**、`ui_bottom()` 跟着从 `g_open` 换成 `g_panel_drawn`；实测开面板 `900x32`（28,800 px，整窗的 **4.6%**）、收面板 `900x132`（118,800 px），窗口日志里再没有一条 `900x700`；②托盘图标自绘——新增 `tray_icon.h/.c`（纯 C、无 `windows.h`、不分配堆），归一化形状（深底圆角 `#2E3742` + 白页 `#F2F4F7` + 蓝页眉 `#4A90E2` + 三条灰线 `#8A94A6`）、4×4 超采样抗锯齿、写真 ICO 容器（`ICONDIR` + 16 字节条目 + 40 字节 `BITMAPINFOHEADER` + 32bpp BGRA 自下而上 + 1bpp AND 掩码，`biHeight = 2*size`），`tray.c` 用 `CreateDIBSection`（`biHeight=-size`）+ `CreateIconIndirect` 现做 HICON，`--selftest-tray` 逐字段验 ICO 并把 `mini-ele.ico`（17,542 字节，16/24/32/48 四张）落盘；`--selftest-ui` **49 项**（本片 +2：开面板只脏 32、收面板只脏到原面板底边）、`--selftest-tray` 通过、九页 dirty 全 0 不一致、十张老基线逐字节一致；PiP 实拍开面板/收面板各一张 + 日志两条条带；体积 9,961,998 → **9,978,894**（+16,896，63.44%），`deps\` 零新增、第三方源码未动） |
| 16 | 文本输入与 IME（第一片 Unicode / IME + 码点光标 / 后续 选区 / 密码框 / 多行 textarea / 光标闪烁 / 点选落点 / maxlength） | ✅ **第一片完成**：`SDL_EVENT_TEXT_INPUT` / `SDL_EVENT_TEXT_EDITING` 接进事件泵 —— 中文、全角标点、emoji、带音标的字母都能进 `<input>`（此前 `edit_apply_key` 只认 `0x20..0x7E`，`TEXT_INPUT` 连分支都没有）。光标内部仍是**字节偏移**，但凡"挪一格 / 删一个"和 JS 的 `selectionStart` 全走**码点**（六个 `u8_*` 辅助函数，无分配）。同一次按键 SDL 会同时给 `KEY_DOWN` 和 `TEXT_INPUT`，所以 ASCII 仍由按键插一次、`page_text_input` 用 `edit_key_char` 按"忽略大小写比对"去重：相同就吞、只有大小写不同就**就地替换**（顺手修好"Shift 打不出大写"）；preedit（拼音）**只画不写 DOM**（白底 / 深灰字 / 蓝下划线，光标按 `preedit_sel_start` 偏移），`element.value` 里永远只有已提交字符。真机发现：微软拼音走 TSF，`WM_IME_COMPOSITION` 那条路不来、日志里一条 `TEXT_EDITING` 都没有（SDL 用 `ImmGetCompositionStringW` 取值），所以组合态的像素证据改用新加的 `--ime-demo <串>` 离屏出图。`--selftest-js` 130 → **138**（中文插入 / 码点光标 5 / 逐码点退格 / ← 跨中文字符 / é / `selectionStart=2` 插 X / 未聚焦回退码点 2 / `i8`）；九页 dirty 全 0 不一致、十张老基线逐字节一致（`input.png` 也在，顺手清掉了 `tests/input.html` 尾部残留的 `</content>` / `</Write>`）；PiP 实拍中文 `你好ab中文`（光标 6/6、input 2）、大写 `A` + 单个 `x`（8/8、input 4，日志 `按键给的是 'a'，TEXT_INPUT 给的是 'A' → 按后者纠正大小写`）、emoji `光标 6 / 值长度 7`、退格一次整颗消失（5/5）；体积 9,978,894 → **9,987,598**（+8,704，63.5%）。**第二片完成**（点击聚焦 + 点选落点 + 选区）：起手先证伪一个旧结论——此前**根本没有"点击聚焦"**，`page_mouse_down` 只派 `mousedown`、不碰焦点，窗口里"点一下就能打字"其实是验收页自己调 `ti.focus()` 造成的假象。本片补上：`page_mouse_down` 命中 `<input>`（或它的子节点）就先 `focus`、再按点击 x 用**最近字符边界**定光标，点别处在 mousedown 阶段就 `blur`（与浏览器一致）；`page_mouse_up` 的 click 判定放宽成"按下/抬起命中同一个 input 祖先"（否则 input 上永远收不到 click）。选区用 `edit_sel_anchor`（锚点字节，活动端就是 `edit_caret`）：`Shift+←→/Home/End` 扩选、`Ctrl+A` 全选放在 Ctrl 挡板**之前**、有选区时 ←/→ 落到选区端、打字与 Backspace/Delete 整段替换、`page_text_input` 插入前先删选区、`page_mouse_drag` 让主循环在左键压着时每次 MOTION 挪一次活动端。像素上纠正两处：① 度量重构成 `edit_metrics / edit_box_metrics / edit_text_w / edit_byte_at_x`，其中 `get_placement()` 给的是**内容盒**，此前又补了一遍 border+padding，导致光标整体右偏 8 px、选区块落在文字右边的空白里（画了标尺才量出来）；② 选区底色 `#A8D4FF` 铺在文字**之上**（这一版没有 alpha 混合），所以铺完必须把被盖住的这一段用 `render_draw_text` 原色重画一遍，否则选中的字整段消失。JS 侧 `get_sel / set_sel` 走**码点**，`selectionStart/End` 的 setter 收成"移光标"（真选区交给新加的 `setSelectionRange()`），另加 `element.select()`。`--selftest-js` 138 → **166**（+28：点击聚焦 / 三种落点 / Shift 扩选 / Ctrl+A / 打字替换 / 删整段 / 拖动 / 拖回塌掉 / 点框外失焦）；九页 dirty 计数未变、十张老基线九张逐字节一致（`input.png` 是唯一变化，改的正是光标右偏 8 px）；PiP 窗口态实拍点左端=光标 0、点文字中段=光标 2、`Ctrl+A`=选区 0-8（浅蓝底 + 字仍可见）、点框外失焦（读数回落末尾 8）；`cu.drag` 只 warp 指针、不产生 MOTION，"真手拖"这一条仍只有离屏自检覆盖。体积 9,987,598 → **9,998,862**（+11,264，63.6%） |
| 17 | 「能装别人前端项目」（第一片 外链 `<script src>` / 后续 ESM 模块 / DOM 核心 API / 表单控件 / CSS 变量·grid） | 🚧 **第十五片完成**（第五片 48 项 / 第六片 37 项 / 第七片 39 项 / 第八片 26 项 / 第九片 12 项 / 第十片 28 项 / 第十一片 34 项 / 第十二片 20 项 / 第十三片 20 项 / 第十四·十五片 34 项断言全过；第三~十五片细节见上文"现状"与验收清单）。**第十三片（`ResizeObserver` / `IntersectionObserver`）**：两个观察者用固定 JS 定义（100 ms 轮询 `getBoundingClientRect`），初始尺寸/相交状态、`contentRect`、`rootBounds`、`ratio`、`rootMargin`、`threshold`、`unobserve` / `disconnect`。**第十四·十五片（Custom Elements / Shadow DOM）**：注册表 + 解析期与 `createElement` 升级 + 生命周期/属性回调；`attachShadow` 影子根（容器真实参与布局）；`tabIndex` 可写；编辑框无选区时 `Ctrl+C` 回落到页面级 Selection。**第十二片（`contenteditable` / 表单约束）**：`contenteditable=""|true|plaintext-only` 可点击聚焦并进入编辑链，`contentEditable` / `isContentEditable` / `tabIndex` 访问器；Enter 硬换行、↑↓ 跨行同列、Home/End 行首尾；`readonly` / `disabled` 拒绝修改、`maxlength` 按码点拦、`Tab` 跳过 disabled；`<textarea>` 多行光标；`Ctrl+C/V`（SDL 剪贴板）、双击选词、三击选行；修掉布尔属性（`readonly` / `disabled` / `checked`）`getAttribute` 恒空的老 bug。**第十一片（`Range` / `Selection`）**：`contenteditable=""|true|plaintext-only` 可点击聚焦并进入编辑链，`contentEditable` / `isContentEditable` / `tabIndex` 访问器；Enter 硬换行、↑↓ 跨行同列、Home/End 行首尾；`readonly` / `disabled` 拒绝修改、`maxlength` 按码点拦、`Tab` 跳过 disabled；`<textarea>` 多行光标；`Ctrl+C/V`（SDL 剪贴板）、双击选词、三击选行；修掉布尔属性（`readonly` / `disabled` / `checked`）`getAttribute` 恒空的老 bug。**第十一片（`Range` / `Selection`）**：`document.createRange()` 四字段边界、边界方法全套、文本抽取/删除/插入/克隆/比较，`window.getSelection()` 单例与选区容器方法/属性；不画选区高亮，元素子树不搬，偏移按码点。**第十片（`getComputedStyle`）**：`window.getComputedStyle(el[, pseudo])` 返回计算样式快照，30 个字段（display/position/visibility/overflow/overflow-x/y/z-index/color/background-color/font-size/line-height/text-align/width/height/margin×4/padding×4/border-*-width/top·right·bottom·left/opacity/transform），驼峰属性 + `getPropertyValue(kebab)` 双通道；内联 `style` 声明优先（保证"改 style 立刻读得到"），其余走 litehtml `css_properties`；长度按 `val()+units()` 拼成 `200px`/`50%`/`auto` 而不是 `to_string()` 的调试格式；颜色统一 `rgb(r, g, b)`/`rgba(...)`；`font-family`/`font-weight` 无 getter 给空串，`opacity`/`transform` 给渲染事实值 `1`/`none`；伪元素参数忽略。以下为**第二片（DOM 核心 API）**当时的记录：：**第一片**：`collect_scripts` 不再只看 `src` 有没有值——现在把 `src` 与 `type` 一起记下来（`script_block{code, src, external, module}`），`js_run_document_scripts` 对外链脚本按 `host_page_url` 推出来的页面目录（`file:///C:/dir/` → `C:/dir`）用 `mini_ele_file_request()` 读文件，读到的字节与原内联脚本走**同一行 `JS_Eval(..., JS_EVAL_TYPE_GLOBAL)`**，所以外链与内联共用一个全局、顺序严格按文档顺序。三条明确的"不做但要记账"：`type="module"`（ESM 还没接）、`http(s)://` 地址（网络脚本要另立一片）、读不到的文件——三者各留一条 stderr 说明，末尾再用 `跳过 N 段脚本（module / 网络地址 / 读取失败，原因见上）` 汇总。顺带补上 JS 异常诊断：`js_exception_text()` 把异常对象的 `stack` 拼进来，探路 Vue 时那句没有主语的 `TypeError: not a function` 现在带 `at <anonymous> (<script>:9:15854)`。体积 9,998,862 → **10,002,446**（+3,584）。**还没做（第一片）**：ESM（`import` / `type="module"`）、网络脚本、`defer`/`async` 语义。**第二片（DOM 核心 API）**：节点全部是 **Lexbor 真节点**（`create_element` / `create_text_node` / `create_comment`），改完只把引擎的 dirty 立起来，仍走"按 DOM 重建渲染树 + 只重画变了的盒子"那条老链路；新增 `document.createElement/createTextNode/createComment`、`appendChild / insertBefore / removeChild / replaceChild / cloneNode`、`parentNode / firstChild / lastChild / nextSibling / previousSibling / childNodes / children / nodeType / nodeName / nodeValue`、`innerHTML` 读（递归序列化：标签 + 属性 + 文本转义 + 注释）与写（先摘旧子节点再 `lxb_html_document_parse_fragment` 搬进来）、`<template>.content`（片段存在**旁表**里不挂进 DOM，所以模板内容不参与渲染）、以及 `HTMLElement / SVGElement / Element / Node / Text / Comment / DocumentFragment` 七个**占位构造器**（真判定靠 `@@hasInstance`：本工程元素一律算 HTML 命名空间，`SVGElement` 恒假）。两处诚实取舍：**移除节点只摘链不销毁**（JS 手里的包装指针不悬空，代价是反复增删的内存留到关页面）；`<template>` 的 content 用旁表记账（挂进 DOM 会让模板内容被渲染）。顺带修掉一个**老 bug**：`hit_node` 以前只吃 `get_over_element()`，而它只有真 hover（MOTION）才刷新——自动化 `Warp` 出来的点击、脚本刚建的节点，命中目标全落到 `body`（`[probe] mousedown target=BODY` 就是这么来的）；现在改成**按坐标自己从渲染树取最深元素**（用的正是 litehtml `on_mouse_over` 那套 `get_element_by_point`）。另外事件派发末尾加了一次 `drain_jobs`，让"点了按钮 → Vue 改状态 → `Promise.then(flushJobs)` → patch DOM"在同一帧落地。**验收**：Vue **3.5.13 UMD**（157,924 字节，走 `<script src>`）能**挂载、按状态增删并重绘**——`tests\dom_core.html` 离屏 `build\stage17b_dom_core.png`（51,349 字节）读到"patch 后 DOM：6 个 `<li>` → ?/乙/丙/丁/戊/?"（删掉「甲」、追加「丁」「戊」）、"子节点 5（首个 SPAN）｜innerHTML 往返 59→16｜`template.content` 子节点 1"；窗口态实拍 3 次「加一项」+ 1 次「删最后一项」→ 列表 4 → 7 → 6 项、计数"已点 4 次"、文档高度 340→397→378 px；`tests\click_probe.html` 旁证 620×380 窗口里 `mousedown/mouseup/click` 的 target 全是 `BUTTON#b`（修前是 `BODY`），并落一条 `重绘 #2 14,94 592x17（脏区）`——只重画那一行。回归：`--selftest-js` **166 项不变**、`--selftest-ui` 49、`--selftest-tabs` 22、`--selftest-tray` 通过（`ICO 容器 = 17542 字节`）、九页 dirty **483/482/479×6/480 全 0 不一致**、**十张基线逐字节 SAME**、第一片验收页 `stage17b_script_src.png` 仍是 34,257。体积 10,002,446 → **10,019,342**（+16,896，63.7%，余量约 5.44 MB）。**第二片当时没做、后续已补**：`querySelectorAll` / `getBoundingClientRect`（第四片，Lexbor 选择器引擎 + 视口坐标）、`classList` / `dataset` / `element.attributes` / `insertAdjacentHTML` / `outerHTML`（第五片，48 项断言全过）；**仍未做**：`createElementNS`（SVG / MathML 分支）、`getComputedStyle`；`MutationObserver` 不支持 `observe(document)`（`offsetParent` / `getClientRects` 与 `classList` 的 token 校验已在第九片补上） |


详见 `ROADMAP.md`。

构建产物现状（2026-11-17 实测）：
- `build\mini-ele.exe` 单个文件 **约 9.94 MB**（10,419,726 字节；全静态链接，不需要 MinGW 运行时 DLL，双击可运行；阶段2 是 7.74 MB，阶段3 接入 QuickJS 后 +1.22 MB，其中 `libquickjs.a` 本身 1.38 MB；阶段4 没有新增依赖，体积持平 9,411,086 字节；共享字体字节改动后 9,412,622 字节；阶段4.5 脏矩形 + 自检开关 +4,608 字节；阶段5 引入 Clay 0.14 单头文件 +190,976 字节，面板对齐 + 托盘 +5,632 字节，统一测试的两处输入归属修复 +1,024 字节；阶段6 动作行 + 标题 + 对话框接线 +8,192 字节；阶段7 定时器队列 + document 级监听 + scrollTop 存取器 +14,848 字节；阶段8 快照 diff 局部重绘 +7,168 字节；阶段8 收尾 文本零分配读取 + 三个无窗口诊断入口 +4,096 字节；阶段9 容器滚动 +2,560 字节；阶段10 容器滚动 JS 侧 +8,704 字节；阶段11 元素几何 +5,120 字节；阶段12 第一片 键盘事件通道 +4,608 字节；阶段12 第二片 焦点链 +10,752 字节；阶段12 第三片 输入框的值与光标 +18,432 字节；阶段13 第一片 localStorage 落盘 +26,624 字节；阶段13 第二片 fetch/WinHTTP +38,400 字节（其中 WinHTTP 静态链接只占 512 字节）；阶段13 第三片 sessionStorage + `storage` 跨页事件 + `setInterval` +13,824 字节；**阶段14 canvas 2D +141,312 字节**；**阶段15 第一片 标题跟随 + 滚动位置保持 +6,656 字节**、**第二片 blit-scroll + 多矩形脏区 +11,776 字节**、**第三片 多标签 + 拖拽打开 +24,064 字节**、**第四片 菜单条带脏区 + 自绘托盘图标 +16,896 字节**、**阶段16 第一片 Unicode / IME + 码点光标 +8,704 字节**、**第二片 点击聚焦 + 点选落点 + 选区 +11,264 字节**、**阶段17 第一片 外链 `<script src>` + 异常 stack +3,584 字节**、**第二片 DOM 核心 API + 构造器占位 + 按坐标命中 +16,896 字节**、**第三片 ESM（module + 静态 import + 模块加载器）+9,728 字节**、**第四片 查询与几何（Lexbor 选择器引擎 + `getBoundingClientRect` / `scrollIntoView`）+253,952 字节**、**第五片 属性家族（`classList` / `dataset` / `attributes` / `outerHTML` / `insertAdjacentHTML`）+22,016 字节**、**第六片 异步与观察者（`queueMicrotask` / `MutationObserver` / `CustomEvent`）+23,552 字节**（**10,328,590 字节**，占 15 MB 硬线的 **65.7%**，余量 5,400,050 ≈ 5.15 MB；第四片这笔是"浏览器级选择器"的价钱，代价与取舍见 `ROADMAP.md` 第四片第 5 节；第五片几乎全是 JS 侧包装，第六片是 C 记账结构 + JS 回调打包，都没有引入任何第三方代码；**第七片 模块映射·命中·滚动·NamedNodeMap +10,752 字节**（10,339,342 字节）、**第八片 elementsFromPoint·caret·classList 迭代·tagName·import scopes +16,896 字节**（**10,356,238 字节**，占 15 MB 硬线的 **65.8%**，余量 5,372,402 ≈ 5.12 MB）、**第九片 网络脚本·网络模块·classList 校验·offsetParent/getClientRects +5,632 字节**（10,361,870 字节）、**第十片 getComputedStyle +4,608 字节**（10,366,478 字节）、**第十一片 Range/Selection +26,624 字节**、**第十二片 contenteditable/表单约束/剪贴板 +11,776 字节**、**第十三片 ResizeObserver/IntersectionObserver +6,144 字节**、**第十四片 Custom Elements/Shadow DOM +8,192 字节**、**第十五片 tabIndex 写入 + 页面级 Selection 剪贴板 +512 字节**（**10,419,726 字节**，占 15 MB 硬线的 **66.2%**，余量 5,308,914 ≈ 5.06 MB），同样是零第三方改动）

- **阶段20–42 后交付体积**：`build\mini-ele.exe` **12,573,198 字节**
（11.98 MiB，占 15 MiB 的 79.89%，余量 3,162,610 字节）；阶段20 为 11,057,678，
阶段21 开 SIMD+GC 后 +136,192，阶段22 文件下载 +18,432，阶段23 DevTools 控制台
与 F12 抽屉 +693,760，**阶段24 内嵌 Eruda 3.4.3 +514,048**，**阶段25 的
`@font-face` / WOFF1 / puff +38,400**，**阶段26 network 数据源（URL 拆解 shim / Headers.forEach / XHR 2·3）+8,704**，**阶段27 崩溃诊断（UEF + minidump + 链接期 map + 符号化工具）+48,640**，**阶段28 运行期日志落盘（console 双写 + 1 MiB 滚动）+5,632**，**阶段29 `sources` 取源码（`location.href` 改文档 URL）+2,560**，**阶段34 锚点/跨文档导航/reload +3,584**、**阶段35 文档级后退栈 +4,096**、**阶段36 `target=_blank` 新标签 +3,584**、**阶段37 HTTP(S) 顶层文档 +6,144**、**阶段38 HTTP 文档元数据 +2,560**、**阶段39 `light-dark()` 与 `color-scheme` 默认色 +3,072**、**阶段40 HTTP cookie / 会话 +0 字节**、**阶段41 网络文档相对模块 +512 字节**、**阶段42 gzip 响应 +6,656 字节**。便携包
`build\mini-ele-0.1.0-win64.zip` **5,385,891 字节**（`build\dist` 46 文件
**14,986,865 字节**），包含 SIMDe 的 `licenses\SIMDe-COPYING.txt`、
Eruda 的 `licenses\eruda-LICENSE.txt` 与阶段25 起新增的
`licenses\puff-zlib-LICENSE.txt`。
- 已实现：窗口渲染、离屏 `--dump` 导图、圆角抗锯齿、四边边框、**带圆角的边框**、**linear / radial / conic 渐变的逐像素插值**、中英文字、列表、flex 行、**双解析器（`--parser lexbor` 默认 / `gumbo`）**、**内联 `<script>` 执行 + DOM 绑定**（`document.getElementById` / `querySelector` / `textContent` / `style.*` / `console` / `innerWidth`）、**外链 `<script src>`（本地文件与 `http(s)`、按文档顺序、与外链/内联共用一个全局；网络 `type="module"` 与读不到的文件各自留一条跳过日志并汇总计数）**、**JS 异常带 stack（`js_exception_text()` 拼 `stack`，一眼看到出错脚本与行列）**、**`addEventListener`（click / mousedown / mouseup / mouseover / mouseout，含冒泡与 `stopPropagation`）**、**文档级滚轮滚动**、**窗口 resize 后按新宽度重排**、**CSS `cursor` 生效（箭头 / 手型 / 文本）**、**CSS `:hover`**、**Clay 原生外壳（顶栏 32px + 文件/视图/关于三块下拉面板，覆盖在页面上、不占页面布局）**、**外壳动作行接真实功能（打开本地 HTML / 重新载入 / 退出）＋ 快捷键 Ctrl+O / F5 / Ctrl+Q**、**窗口标题跟随 `<title>`**、**点 X 退到托盘（进程不退）**、**托盘图标单击唤回**、**重建后按快照 diff 只重画变了的盒子**、**`overflow: auto/scroll` 容器级滚动（滚轮先归容器，容器到底/到顶后链式滚整页）**、**容器滚动的 JS 侧：容器自己的 `scroll` 事件（不冒泡）+ 元素级 `scrollTop / scrollLeft` 可读可写（写值也派发事件、到边界静默夹取）**、**元素几何：`clientWidth/Height` / `scrollWidth/Height` / `offsetLeft/Top/Width/Height`（含 `documentElement`/`body`，可直接算"还能滚多远"）**、**键盘事件进页面（`keydown` / `keyup`，带 `key` / `keyCode` / 修饰键 / `repeat`；外壳快捷键优先且成对吞掉 keydown+keyup）**、**焦点链（`document.activeElement` / `element.focus()·blur()` / `focus`·`blur` 事件 / Tab·Shift+Tab 步进）**、**`document.title` 读写并跟随窗口标题（改标题不触发重建）+ F5 重载后滚动位置保持**、**整页滚动搬像素（blit-scroll）+ 最多 8 个矩形脏区**、**`<canvas>` 2D（`getContext("2d")` 缓存同一对象；矩形 / 路径 / 圆弧 / 贝塞尔 / 填充描边 / 变换 / `clip` / `save·restore` / `fillText`·`strokeText`·`measureText` / `getImageData`·`putImageData` / `drawImage`；画布动画每帧只脏画布盒子）**、**多标签（标签条只在标签 >1 时出现、上限 6 个、`Ctrl+T` 新建 / `Ctrl+W` 关闭 / `Ctrl+Tab` 前后切、把 HTML 文件拖进窗口新开标签、标签名跟 `document.title` 同帧变）**、**菜单开合只重画"顶栏（含标签条）∪ 上一帧面板"条带（开面板 900×32、收面板 900×132，不再是整窗 900×700）**、**托盘图标自绘（`.ico` 容器在内存里现做：深底圆角 + 白页 + 蓝页眉 + 三条灰线，4×4 超采样，不依赖系统 `IDI_APPLICATION` 与任何图标文件）**、**Unicode / IME 文本输入（`TEXT_INPUT` 通道让中文·全角标点·emoji 进得来；光标/退格/←→ 全按**码点**走；同键去重顺手修好 Shift 大写；拼音组合串只画不写 DOM；IME 候选窗贴光标用 `SDL_SetTextInputArea`）**、**DOM 核心 API（`createElement / createTextNode / createComment`、`appendChild / insertBefore / removeChild / replaceChild / cloneNode`、`parentNode / firstChild / lastChild / nextSibling / previousSibling / childNodes / children / nodeType / nodeName / nodeValue`、`innerHTML` 读写、`<template>.content`、`HTMLElement / SVGElement / Element / Node / Text / Comment / DocumentFragment` 占位构造器——**Vue 3.5.13 IIFE（global）构建能挂载、按状态增删并重绘**；事件派发改按坐标从渲染树取最深元素，不再依赖 hover 残留）**、**查询与几何（`document/element.querySelectorAll`、`element.querySelector`、`matches`、`closest` 走 Lexbor 自带 CSS 选择器引擎——组合符 / 属性选择器 / `:nth-child` / 分组都能认；`getBoundingClientRect` 给视口坐标（= offset − 页面滚动）；`scrollIntoView()` 滚页面并按 `scroll_max` 夹取；`getElementsByClassName` / `getElementsByTagName` 也在）**、**属性家族（`classList` 是 `class` 属性的活视图、`dataset` 是走 Proxy 的 `data-*` 活视图、`attributes`/`getAttributeNames` 给快照数组、`toggleAttribute` 只翻"在不在"、`outerHTML` 读写（序列化带转义、void 元素不写尾标签、`<template>` 写它的 content）、`insertAdjacentHTML`/`insertAdjacentText` 四个位置；`setAttribute('hidden','')` 这种"空值属性"从这一片起才真的加得上）**、**点击聚焦 + 点选落点 + 选区（点进 `<input>` 就聚焦并按 x 找最近字符边界、点别处 mousedown 即失焦；`Shift+←→/Home/End` 扩选、`Ctrl+A`、按住左键拖选、有选区时打字/Backspace/Delete 整段替换；选区画浅蓝底并把被盖住的字重绘一遍；JS 侧 `setSelectionRange()` / `select()`，`selectionStart/End` 的 setter 仍是"移光标"）**、**`contenteditable` 与表单约束（空属性 / `true` / `plaintext-only` 可编辑，Enter 换行、↑↓ 跨行、Home/End 行首尾，`readonly`/`disabled` 拒改、`maxlength` 按码点拦、`Tab` 跳过 disabled；`<textarea>` 多行光标；`Ctrl+C/V` 走 SDL 剪贴板、双击选词、三击选行；`contentEditable`/`isContentEditable`/`tabIndex` 访问器，`tabIndex` 可写）**、**`ResizeObserver` / `IntersectionObserver`（100 ms 轮询几何；初始尺寸/相交状态、`contentRect`、`boundingClientRect`、`rootBounds`、`intersectionRatio`、`rootMargin` / `threshold`、`unobserve` / `disconnect` 都在；`intersectionRatio` 以目标自身面积计）**、**Custom Elements + Shadow DOM（`customElements.define/get/whenDefined/upgrade`、解析期与 `createElement` 都升级、`connectedCallback` / `disconnectedCallback` / `observedAttributes` + `attributeChangedCallback`；`attachShadow({mode})`、`shadowRoot`、影子根 `appendChild/querySelector/innerHTML/children`，影子内容用宿主内容器真实参与布局）**、**DevTools 控制台最小闭环（`console.log/info/warn/error` 与六类未捕获异常进宿主环形缓冲；`--dump-log` 无头导出；阶段23 是 F12 底部 Clay 抽屉、分级着色、滚轮翻页、Esc 关闭，阶段24 起 F12 改为 Eruda 面板、抽屉挪到 Ctrl+Shift+D）**、**Eruda 3.4.3 面板（`assets/eruda.js` 经 objcopy 内嵌、`--devtools` 离屏可开；F12 注入并显示，console / elements / network / resources / sources / info / snippets / settings 八个 tab 都能点开（阶段29 起 `sources` 用 `location.href` 的文档 URL 取到当前页源码，整页铺满、长文件可滚动）；为它补了 `Node` 的 nodeType 常量（构造器 + `Element.prototype` 两侧）与 vendored litehtml 的 `pointer-events: auto/none/all` 命中语义）**
- **文档级后退栈（阶段35）**：`history.back/forward/go` 可在不同 HTML 文档之间
  回退/前进；每个标签独立一条文档 URL 栈（上限 16），`assign` 压栈、`replace`
  截断前进、`reload` 保当前条；`history.length = 文档条数 + 本页同文档条数 - 1`；
  跨文档回退保留目标 URL 的 `?query#hash`，同页 `pushState/hash` 的 URL 回写当前条。
- **`target=_blank` 新标签（阶段36）**：本地 `file:///` 与 `http(s)` 的 `target="_blank"`
  都会在活动标签右侧开新标签并切过去；新标签的文档历史从 `length=1` 独立起步，
  A/B/C 三页前进后退互不影响；新标签一律 `noopener`，`window.opener === null`；
  标签满 6 个不开；`window.open` 保持独立进程窗口。
- **HTTP(S) 顶层文档（阶段37）**：`--html http(s)://…`、`location.assign/href`、文档
  历史跳转和 `target=_blank` 都能载入网络文档；外链 CSS、经典脚本、相对图片、
  `fetch()` 按文档 URL 目录取。cookie / 会话已由阶段40 接管；阶段41 起网络文档的入口
  `type=module`、相对静态 `import` 与根路径动态 `import()` 都按 URL 归一化；
  gzip 响应从阶段42 起自动解压（br / deflate 未接）。
- **HTTP 文档元数据（阶段38）**：重定向后的最终 URL 写回 `location.href` 与相对资源
  基准；`Content-Type` 的 charset 优先，其次扫前 4 KB 的 `<meta charset>`，GBK /
  GB2312 / GB18030 / Big5 / Shift_JIS / EUC-KR / Windows-1252 转 UTF-8 后再解析。
  未声明 charset 且不是 UTF-8 的文档仍可能乱码；重定向后的外链 CSS/脚本仍按请求 URL
  （不是最终 URL）算基准。
- **`light-dark()` 与默认色（阶段39）**：litehtml 的颜色解析入口认
  `light-dark(a, b)`，按 `container->is_dark_mode()` 选分支；`color-scheme:
  light dark` 的紧凑解析串按"跟随系统"处理，不再误判成深色主题。`example.com`
  浅底黑字可读。只跟系统主题走，元素级 `color-scheme: light` / `dark` 的局部强制
  尚未实现。
- **HTTP cookie / 会话（阶段40）**：`src/net_win.cpp` 增加进程级 `http_session()`，
  普通请求与下载共用同一个 WinHTTP session；`Set-Cookie` 在 302 链中间响应也接住，
  后续图片 / CSS / fetch / 新文档请求自动带 `Cookie`。只存在进程内，退出即丢；
  `document.cookie` 仍是 JS 侧独立内存表，与 WinHTTP jar 不互通。
- **网络文档相对模块（阶段41）**：网络文档的入口 `<script type=module src="./entry.js">`
  不再走本地 `path_resolve`（那里会把 `http://` 折成 `http:/`），而是按文档 URL 解析；
  入口模块里的相对静态 `import` 与根路径动态 `import("/dir/x.js")` 也走 `url_resolve`。
  本地模块路径行为不变；裸模块名仍需 import map。
- **gzip 响应（阶段42）**：`do_http()` 默认发 `Accept-Encoding: gzip`，响应头
  `Content-Encoding: gzip` 时剥 gzip 头 / trailer，用 puff 解出一段裸 deflate，
  再按 ISIZE 分配输出；HTML、CSS、JS、`fetch()` 都走同一条路。8 MB 解压上限；
  流式下载仍用 identity，不在这条路径里。
- 运行内存（2026-11-13 实测）：`tests/events.html` 900x700 真窗口 工作集 **72.89 MB** / 私有 58.02 MB（阶段5 是 77.22 / 58.57，差异在采样波动范围）；阶段7 用 `index.html` 同口径重测为 **73.64 MB / 60.93 MB**（+0.75 / +2.9，见 `ARCHITECTURE.md` §8.7）。`tests/js_gap.html`（每 250ms 改一次 DOM、持续重建）在阶段8 收尾修掉漏点后为 **78.19 → 78.48 MB**（220 秒 12 次采样全平）。字体走页面同一份 `msyh.ttc`，没有额外拉粗体那 16.10 MB。明细见 `ARCHITECTURE.md` §8。
- 尚未实现：**`defer`/`async` 属性语义、import map 的 `integrity`、JSON import attributes、顶层 `await`、CJS `require`**；`dashed/dotted/double` 边框样式、box-shadow / filter；**DOM 这一层只做了"库真需要的那些"：`classList` 的 token 合法性校验（`add("")` / `add("a b")` 的 `DOMException` 语义）、`dataset` 对"直接写 `data-foo` 前缀键"的拦截（`offsetParent`、`getClientRects()`、`getComputedStyle` 已在第九/第十片补上）；`createElementNS`（SVG / MathML 分支）还没有（`elementsFromPoint` 只按祖先链收、**不返回同点重叠的兄弟元素**；`caretPositionFromPoint` 在非编辑元素上给首个文本节点 + offset 0，没有逐字宽度反查）；`classList` 每次访问新建对象（`el.classList === el.classList` 为假，未缓存身份）；`querySelectorAll` 返回**数组**而不是 `NodeList`（`length`/下标/`forEach` 在，缺 `item()`）；选择器里的 `:hover` / `:focus` 这类动态伪类按静态树判，不跟交互状态；`getBoundingClientRect` 对**行内元素**按首个布局盒报宽（实测比可见框窄，点击仍准是因为命中走布局树）；**移出 DOM 的节点只摘链不销毁**（JS 里握着的包装指针不会悬空，代价是反复增删的内存留到关页面）；`<template>.content` 用旁表记账，模板内容不在文档树里**；**焦点链没有 `focusin/focusout`、没有引擎自绘 focus 环、`:focus` 伪类不可用、不做 `tabindex` 正数排序**；**Shadow DOM 是轻量版：影子内容放在宿主内一个容器里（能布局能绘制），但 `<style>` 不是封闭作用域、`<slot>` 不做投影、light DOM 与影子内容会同时存在；Custom Elements 的构造器不是"在既有节点上执行"，而是 `new` 一次后复制自有字段，构造函数里直接改 DOM 的组件的副作用会丢**；**`<input>` 仍只支持单行：密码框圆点、光标闪烁还没有；`<textarea>` 已支持 Enter 与多行光标，但没有软换行视觉断行（只按 `\n` 切），contenteditable 输入会整体重写元素文本（会抹掉内部行内标签）而且是纯文本编辑**（litehtml 没有表单元素类，只能"value 当文本节点 + 自画光标"）；`overflow:hidden/visible` 元素的 `scrollHeight` 只能返回盒子高度（litehtml 只给 `auto/scroll` 建 `scroll_view`）；横向 `scrollLeft` 与纵向同构但验收页只覆盖纵向；**canvas 2D 没有渐变 / 阴影 / `globalCompositeOperation` / `Path2D` / `Image` / `toDataURL` / `createPattern` / `setLineDash`，`save/restore` 不回滚 `fillStyle` 字符串，改 `width/height` 属性不重建位图**；**DevTools 是 Eruda 面板而不是 CDP：没有 `Runtime.evaluate`（eruda 的 console 输入框走页面 JS，不是宿主求值接口）、没有断点/单步、没有堆快照、不能远程连；`sources` 面板阶段29 起能取当前文档源码（`location.href` 改为文档 URL），整页铺满、长文件可在内部 `.luna-text-viewer` 里滚动；`network` 面板阶段26 起已能列表（URL / 状态码 / 类型 / 大小来自内嵌 chobitsu hook 的 fetch·XHR，不是 CDP 的 Resource Timing），注入之后发起的请求请求头有值，但页面加载期（注入前）的请求不在表里；POST 的 `data`、请求头与响应体阶段31 已实测（详情面板可见），Type 列不再空着；`@font-face` 只支持**内联 `data:` URI** 的 ttf/otf/woff1（Eruda 的九个图标字体已在阶段25 全部登记，**外部 `url()` 字体文件与 woff2 不支持**）；树的**方向键展开/折叠**上游就没有（`luna-dom-viewer` 源码里没有 `ArrowRight`），只能点箭头；宿主侧日志缓冲仍是 600 行封顶、只在内存（阶段27 起**崩溃时**会落盘报告 + minidump；阶段28 起每条 console 同时落 `%LOCALAPPDATA%\mini-ele\logs\mini-ele.log`，1 MiB 滚动、只留两份旧档，但不按天切分、不做远程上报）**
- 文档级历史的边界（阶段35）：只存 URL，旧文档的 `history.state` 与同页多条
  `pushState` 条目在跨文档回退后不恢复（`state` 为 `null`）；跨文档恢复不补发
  `popstate`；每个标签上限 16 条，更早的条目丢弃；`http(s)://` 文档已可载入，
  cookie / 会话从阶段40 起由共享 WinHTTP session 接管；charset 与重定向最终 URL 已由阶段38 接管（见下一条）。
- `target=_blank` 的边界（阶段36/37）：`file:///` 与 `http(s)` 都开同进程新标签，标签已满
  6 个时不打开；不创建 `opener` WindowProxy，`window.opener` 恒为 `null`；
  `_top`/`_parent`/命名窗口仍按当前标签处理；`window.open` 未改成新标签。
- 解析器契约（R18，2026-11-13 拍板）：默认 **Lexbor**（页面默认执行内联脚本）；`--parser gumbo` 只作布局/绘制对照与回退，**不执行脚本、不保证布局一致**；Lexbor 解析失败回退 gumbo 时画面顶部画橙色降级提示条（证据：`build\fallback_banner.png`，用 `MINI_ELE_FORCE_FALLBACK=1` 复现）
- 重绘开销（阶段4.5 实测）：hover 换色只重画按钮盒子 `60x36`（2160 px²，占 900x700 的 **0.34%**），此前是整屏 630,000 px²；**阶段8 起 JS 改 DOM 的重建也不再整屏**（见下一条），滚动 / resize 仍整屏，**容器内滚动只脏容器盒子**（阶段9）。正确性用 `--selftest-dirty` 自检：464 个悬停位置 + 3 次点击重建 + 3 次滚动 + 3 次定时器重建 + 4 次容器滚动，共 **477 个用例**（events / js_gap）／**474 个**（overflow / scroll_top / geometry / keyboard / focus / input），局部重绘与整屏重绘**逐像素全等**（证据：`build\stage12_dirty_events.log`、`build\stage12_dirty_overflow.log`、`build\stage12_dirty_scroll_top.log`、`build\stage12_dirty_geometry.log`、`build\stage12_dirty_keyboard.log`）
- 重建后的局部重绘（阶段8 实测）：重建仍是整棵树（litehtml 看不见 JS 改的 DOM），但重绘只覆盖"真正变了的盒子"。`js_gap.html` 每次重建的脏区 **119x22 = 2,618 px（占 900x700 的 0.42%）**，此前是整屏 630,000 px；窗口态实测 `192x22 / 200x22 / 208x22`（文字宽度随计数位数变化）。日志限流后同长度运行 **54 行**（阶段7 是 1839 行）。四条硬约束写在 `RULES.md` R31 / `ARCHITECTURE.md` §2.12：快照只能在上次 `render()` 之后拍、指纹只混"自己 + 直属文本"、绘制范围取子树并集、脏区四周留 2 px
- 阶段8 收尾查清并修掉的内存增长（2026-11-13）：`js_gap.html` 真窗口约 3 分钟原本 85.08 → 117.35 MB、私有 73.50 → 105.53 MB（**+4 MB / 12 秒**且不收敛）。定位结论：**不是 litehtml、不是 JS、不是我们的容器缓存，而是 Lexbor 的 `lxb_dom_node_text_content()`**——它在文档自己的池里新建一个文本节点再拷内容返回，DOM 活多久就占多久（本项目 DOM 活到页面关闭），于是每次重建按文本量留一块。修法（R1 内）：新增零分配的 `lexbor_node_text()` 直读节点自带缓冲区，替换 9 处调用。修完 PiP 真窗口 **220 秒 / 4,288 次重建**：工作集 **78.19 → 78.48 MB**、私有 66.58 → 66.68 MB，两轮 12 次采样全平；`--bench-only 6000` 从 49.3 → 91.3 MB 的线性曲线也变成"前 200 次预热后平住"。明细与逐步对照见 `ARCHITECTURE.md` §8.8.1，证据 `build\stage8_fix_window.log` / `build\stage8_fix_pip_js_gap.png`
- 外壳开销（阶段5 实测 + 阶段15 第四片改口径）：指针在外壳区域移动时，脏区只有顶栏那一条 `900x32`（外壳自己算，页面只重画被它盖住的部分）；**菜单开合现在也只脏条带**——展开 `900x32`（面板不透明，把下面盖住的页面像素不用重画），收起 `900x132`（顶栏 ∪ 上一帧那 100 px 面板），判据是 `g_panel_drawn`（"上一帧真画过面板"，`g_open` 收起后 `g_panel_*` 还是旧值不能当判据），整窗 630,000 px → 28,800 / 118,800，见 `RULES.md` R46 与 `ARCHITECTURE.md` §8.22.1。下拉面板**跟随被点的那一项对齐**（锚点校正重排，见 R23），实测文件 63 / 视图 105 / 关于 147。外壳自检 `--selftest-ui` **49 项**全通过（含本片新增的开/收面板两条脏区断言）、托盘自检 `--selftest-tray` 通过（证据见下文）
- 托盘（阶段5 收尾 + 阶段15 第四片）：独立线程 + 一个"屏幕外 1x1、从不进前台"的窗口 + `Shell_NotifyIcon`，菜单"显示窗口 / 隐藏窗口 / 退出"，和 SDL 只通过三个原子标志交换请求（见 `RULES.md` R22）。没有 explorer 的会话里注册会失败，此时降级为"没有托盘，只在任务栏出现"，不影响窗口。**图标是自绘的**（`tray_icon.c` 出字节 → `CreateDIBSection` + `CreateIconIndirect` 建 `HICON`，尺寸取 `SM_CXSMICON`；自绘失败才回落 `IDI_APPLICATION`），只在启动时建一次、不响应 DPI 变化。**弹菜单前必须先自抢前台**（`AttachThreadInput` + `SetForegroundWindow`），否则窗口失焦时菜单"看得见、点不动"；菜单锚点用 `GetCursorPos()`，不用 `GetMessagePos()`（后者在托盘回调里可能是 `(0,0)`，菜单会弹到屏幕左上角）
- 输入归属（统一测试实测，见 `RULES.md` R24）：滚轮归外壳还是归页面，用 `SDL_EVENT_MOUSE_WHEEL` 自带的 `mouse_x / mouse_y` 现算（`ui_hit_test()` 只读判定），不再依赖"上一次 motion 留下的状态"——程序化滚轮只发 wheel 不发 motion，旧写法会让压在顶栏上的滚轮滚到页面
- 整屏重绘归因（统一测试实测，窗口里实滚 12 次）：整屏 20 次（**滚动 16 / 暴露与重排请求 4**），脏区 13 次全是顶栏 `0,0 900x32`。结论：滚动是整屏重绘的绝对主力，脏矩形没有覆盖 `scroll` 路径（要便宜就得做 blit-scroll，属新立项）
- 窗口态复核（2026-11-13 已在 PiP 虚拟桌面走通，`ROADMAP.md`「阶段5 收尾：统一测试」有逐项表格）：三块面板各自对齐、面板内容、点空白收面板且不漏给页面、页面滚轮 660/720/360 px、滚轮压顶栏页面不动、托盘左键唤回（滚动位置保留）、托盘右键菜单三项与"隐藏/退出"真的执行（`cmd=1002 / 1003`）
- 阶段5 验收口径：**两条腿都跑过了**——离屏口子是 `--ui` 把外壳叠到导出的 PNG 上、`--ui-panel N` 指定展开哪块面板；真窗口态则是在 PiP 虚拟桌面里起窗、用 CU 截图并实操复核（此前"CU 抓不到本窗口"的结论已作废，正确路径见 `ROADMAP.md`「阶段5 收尾：统一测试」）
- 阶段6 外壳接线（动作行 / 快捷键 / 标题 / 关窗退托盘）：文件面板三行是真实功能——**打开本地 HTML…（Ctrl+O）** 走 `SDL_ShowOpenFileDialog` 原生对话框，**重新载入（F5）** 与 **退出（Ctrl+Q）** 与快捷键同一条路径；外壳只交出 `UI_ACTION_OPEN/RELOAD/QUIT`，读文件与建页面全在 `main.c`（`RULES.md` R25）。窗口标题跟随文档的 `<title>`（`page_title()` 扫源码，缺失回落 `--title` 再回落 `mini-ele`），载入/重载后重新设置；**JS 改 `document.title` 不跟随**，这是 R27 记的已知限制。**点窗口 X 退到托盘而不是退出**：`SDL_EVENT_WINDOW_CLOSE_REQUESTED → SDL_HideWindow`，同时必须 `SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE,"0")`——SDL3 默认在"最后一个窗口关闭"时补发 `SDL_EVENT_QUIT`，不关这条 hint 的症状是"窗口没了、进程也退了、托盘图标一起消失"（本轮真踩过，见 R26）
- 阶段6 验收口径：窗口态在 PiP 虚拟桌面逐项实点——启动标题 `阶段4 事件验收`、点"打开"弹对话框并切页、点"重新载入"/F5 都重载、点"退出"/Ctrl+Q 真退出、点 X 后**进程仍在**且托盘左键能唤回。`--selftest-ui` 由 23 项增到 **33 项**（新增顶栏 1px 分隔线两端像素、首行动作矩形落在面板内、三行各自只报自己的动作且点完收面板）
- 阶段7 JS 能力补齐：`scrollTop/scrollLeft` 读写（`document.scrollingElement` 返回 `documentElement`）、`wheel` 事件投给 JS（带 `deltaY/deltaX/deltaMode`，`preventDefault()` 能拦住页面滚动）、`setTimeout/clearTimeout`、`requestAnimationFrame/cancelAnimationFrame`、`removeEventListener`、`document.addEventListener` 全部接通。**时间由主循环推进**（每帧一次 `page_tick`，引擎不开循环/线程，同帧注册不执行、每帧上限 64 个，见 `RULES.md` R28）。`--selftest-js` 用假时钟 + `page_element_text()` 读 DOM 断言，**16 项全通过**；窗口态在 PiP 里实点五项（悬停变绿、点击滚到 600、滚轮投 JS 且 `preventDefault` 生效、三次后自动摘监听、顶栏面板常开）——证据 `build\stage7_window_ok.png`、`build\stage7_panel_file.png`
- 阶段7 踩的两个"页面在动才暴露"的 bug（都写进 `RULES.md` R29/R30）：① `rebuild_if_dirty()` 先夹滚动再 render 会把 JS 设的 `scrollTop` 打回 0；② 页面整屏重绘会盖掉顶栏与面板、重建会清掉 litehtml 的悬停状态（症状分别是"面板一闪就没"和"悬停不变色但点击正常"）
- 阶段9 容器级滚动：滚轮在 JS 的 `preventDefault` 之后**先交给 litehtml** `document::on_scroll()`——它从指针点往下找最内层能吃掉这次滚动的 `overflow:auto/scroll` 元素，改元素自己的 `scroll_view`，返回被滚盒子；外壳把它转视口坐标、四周 +2 px 并入脏区（超过视口 60% 退整屏），返回空才落整页滚动。**"整棵重建不丢容器位置"只对 litehtml 自己的 `rebuild_render_tree()` 成立**：那两个 `save/restore_scroll_views` 是 `document` 的私有实现，本外壳走"Lexbor 常驻 DOM → 新建 document"，不经过它——阶段10 实测改一个字就弹回顶部，补法见下一条。实测容器滚一次脏区 `27,127 424x224`（**94,976 px ≈ 15.1%**，此前整屏）。**踩的坑记在 `RULES.md` R33**：本外壳"正数 = 向下滚"，第一版自检用 `-120` 在 `scroll_top=0` 被夹住、`on_scroll` 返回空，表现是"容器吃掉 4 次"却一行 `容器滚动` 日志都没有——空操作也会被误算成"吃掉了"，所以自检另加了"容器没动"计数。明细见 `ARCHITECTURE.md` §8.9、`ROADMAP.md` 阶段9
- 阶段10 容器滚动的 JS 侧：`page_wheel` 不再走 `document::on_scroll()`（它只回盒子不回元素，拿不到节点就没法派发事件），改成 `root_render()->get_element_by_point(…, is_v_scrollable)` 取 `element::ptr` 再 `v_scroll()`；容器滚完派发**不冒泡**的 `scroll`（冒到 document 会让"监听整页滚动"的代码误判），并在 `after_elem_scroll()` 里脏容器盒子。元素级 `scrollTop / scrollLeft` 用 `render_item::get_scroll_top/left()` 读、`delta = value - cur` 交给 `v_scroll/h_scroll` 写（`scroll_view` 没有 setter，`element::v_scroll(0)` 也不是读接口）。**两个真 bug**：① 整棵重建会把容器滚动位置清零（`scroll_state_save/restore` 按 Lexbor 节点搬回，节点指针跨重建不变）；② 容器滚完没重拍快照，下一次重建的 diff 拿滚动前坐标做基线、报"21 个盒子全动"退整屏（补 `snap_take()` 后是 `变化 1 / 864x17`）。`--selftest-js` 16 → **31 项**。明细见 `RULES.md` R34、`ARCHITECTURE.md` §8.10、`ROADMAP.md` 阶段10
- 阶段11 元素几何：JS 现在能自己算"还能滚多远"。`clientWidth/Height` 与 `offsetWidth/Height` 取 `render_item::pos()`（就是该元素 `scroll_view` 的视口，与 litehtml 的 clamp 同源），`offsetLeft/Top` 取 `get_placement()`（文档坐标），`scrollWidth/Height` = client + 最大滚动。**最大滚动靠"`v_scroll(1<<24)` 读回移动量、再反向滚回来"取**——`scroll_view` 有 `get_max_v_scroll` 但 `render_item::m_scroll_view` 是 `protected` 且没 getter，R1 不许改库；这个往返严格互逆、不标脏、不发事件、不拍快照。`documentElement / body` 的四组值在 JS 层自算（`scrollHeight = 视口高 + host->scroll_max`）。**顺带修正开页顺序**：原来"脚本先跑、最后 render"，内联脚本读几何全是 0（浏览器里布局对 JS 是同步可见的），现在 `js_engine_create` 之后先布局一次再跑脚本——代价是打开文件多一次布局（一次性非每帧），四张基线图逐字节未变。**踩的坑**：QuickJS 的 `JSCFunctionMagic` 把 `magic` 放在**最后一个参数**，按"第三个"写会让所有用 magic 选的字段都返回同一个值（实测全变 200 / 全变 400）。`--selftest-js` 31 → **38 项**。明细见 `RULES.md` R35、`ARCHITECTURE.md` §8.11、`ROADMAP.md` 阶段11
- 验收图：
  - 基线：`build\frame.png`（900x1700，阶段1/2/3/4/5/6 同 hash `E4BD404D…2C0B3D`）
  - 阶段2/3：`build\window_lexbor.png`、`build\window_lexbor_shot.png`、`build\console_utf8.png`、`build\script.png`、`build\script_gumbo.png`、`build\window_script_shot.png`
  - 阶段4：`build\stage4_after_click.png`（点击后按钮变橙、"点击了 1 次，target.id = btn"）、`build\stage4_bubble.png`（count=2 + 红字冒泡行）、`build\stage4_scroll_fixed.png`（滚轮后第1~7段连续绘制）、`build\stage4_scroll_before_fix.png`（clip 未修时的错误画面，对照用）、`build\stage4_resized.png`（拖边框缩到 667x700 后重排）、`build\events.png`（阶段4 离屏帧）
  - 阶段4.5：`build\stage45_selftest.log`（`--selftest-dirty` 的运行记录，含每条 `重绘 …（脏区）` / `重绘 …（整屏）`）；`build\stage45_window.log`（用户真窗口实跑，hover 打出 11 次 `重绘 44,174 60x36（脏区）`、点击后 `重绘 900x700（整屏）`）
  - 阶段5：`build\stage5_bar.png`（只有顶栏）、`build\stage5_file.png` / `build\stage5_panel.png` / `build\stage5_about.png`（三块面板分别展开，且各自贴着被点的那一项；顶栏被点的那一项会亮成 `#313743`）、`build\stage5_crop.png`（左上角 3 倍放大，看边框/圆角/字色）、`build\stage5_smoke.log`（窗口模式 4 秒冒烟跑的 stderr，里面有 `[ui] Clay 外壳已就绪`、`[tray] 托盘图标已添加` 和外壳脏区驱动的 `重绘 0,0 900x32（脏区）`）、`build\stage5_ui_selftest.log`（23 项外壳自检）、`build\stage5_tray_selftest.log`（托盘注册自检）
  - 阶段5 收尾（统一测试）：`build\cu_tray_menu_zoom.png`（托盘右键菜单 4 倍放大，量到"显示/隐藏/退出"三行）、`build\cu_flyout2_zoom.png`（通知区浮窗里本程序图标的位置）、`build\cu_scroll_attr.png`（窗口内滚到 524 px 的画面）、`build\stage5_window_cu.log`（PiP 内窗口 stderr，含 `[tray] 菜单：隐藏窗口` / `[tray] 菜单：退出 mini-ele` 与整屏重绘归因行）、`build\stage5_dirty_selftest.log`、`build\stage5_baseline.log`
  - 阶段6：`build\stage6_file.png`（文件面板三行动作 + 顶栏 1px 分隔线，离屏合成）、`build\stage6_ui_selftest.log`（33 OK / 0 FAIL）、`build\stage6_tray_selftest.log`、`build\stage6_dirty_selftest.log`（470 用例 0 不一致）、`build\stage6_baseline.log`、`build\cu_stage6_now.png`（PiP 全屏截图，像素与几何核对用）、`build\stage6_window_cu.log`（PiP 内窗口 stderr，含 `动作：打开本地 HTML` / `动作：重新载入（F5 等价）` / `动作：退出（Ctrl+Q 等价）` / `关窗请求 → 隐藏到托盘` / `Ctrl+Q → 退出`）、`build\run_stage6_window.bat`（起窗脚本，CRLF）
  - 阶段7：`build\stage7_js_gap.png`（演示页离屏渲染，900x700）、`build\stage7_window_ok.png`（窗口态：滚到 600 px + `点击次数 3 / 监听已移除`）、`build\stage7_panel_file.png`（窗口态：文件面板三行常开、不被 250ms 重绘冲掉）、`build\stage7_hover.png`（悬停变绿 + 手型光标）、`build\stage7_js_selftest.log`（16 OK / 0 FAIL）、`build\stage7_ui_selftest.log`（33 OK）、`build\stage7_dirty_events.log`（470 / 0）、`build\stage7_baseline.log`、`build\stage7_frame.png`（hash 仍 `E4BD404D…2C0B3D`）、`build\run_stage7_window.bat` / `run_stage7_index.bat`（CRLF 起窗脚本）
  - 阶段8：`build\stage8_js_gap.png`（演示页离屏，80,299 字节）、`build\stage8_pip_js_gap.png`（PiP 窗口态实拍：900x700、文档 2400 px、定时器/rAF 计数在涨）、`build\stage8_window_cu.log`（PiP 内窗口 stderr，54 行，含 `DOM 重建 #N：… 脏区 42,226 192x22` 与限流后的 `重绘 #N`）、`build\stage8_js_selftest.log`（16 OK）、`build\stage8_ui_selftest.log`（33 OK）、`build\stage8_tray_selftest.log`（OK）、`build\stage8_dirty_events.log`（473 / 0）、`build\stage8_dirty_jsgap.log`（473 / 0，脏区 42,-250 119x22）、`build\stage8_frame.png`（hash 仍 `E4BD404D…2C0B3D`）、`build\stage8_events.png`（57,739）、`build\stage8_baseline.log`、`build\run_stage8_window.bat`（起窗脚本，CRLF）
  - 阶段8 内存对照：`build\stage8_raf_only.log`（`tests\raf_only.html` 空转对照页启动日志，配合采样表证明"涨在重建、不在循环"）
  - 阶段8 收尾（修内存）：`build\stage8_fix_window.log`（PiP 内窗口 stderr 155 行，末行 `DOM 重建 #4288`）、`build\stage8_fix_pip_js_gap.png`（PiP 实拍：定时器 923 次、rAF 26,336 帧，工作集 78.19 → 78.48 MB）、`build\stage8_bench_fixed.log` / `stage8_bench_fixed_render.log`（修后 3000 次重建曲线）、`build\stage8_churn_fixed.log`（修后 churn 1200，JS 恒 0.11 MB）、`build\stage8_fix_js.log` / `stage8_fix_ui.log` / `stage8_fix_tray.log` / `stage8_fix_dirty.log`（16 / 33 / OK / 473 用例 0 不一致）、`build\stage8_fix_baseline.log` / `stage8_fix_events.log` / `stage8_fix_jsgap.log`
  - 阶段9：`build\stage9_dirty_overflow.log`（474 用例 / 0 不一致，`容器滚动 4 / 容器吃掉 4 / 容器没动 0`，脏区 `27,127 424x224`）、`build\stage9_dirty_events.log`（477 / 0）、`build\stage9_js.log` / `stage9_ui.log` / `stage9_tray.log`（16 / 33 / OK）、`build\stage9_frame.png`（247,074，hash 仍 `E4BD404D…2C0B3D`）、`stage9_events.png`（57,739）、`stage9_js_gap.png`（80,299）、`stage9_overflow.png`（61,903，容器只露 1~4 行）、`build\stage9_win_before.png` → `stage9_win_after.png`（容器滚到 14~17 行、顶栏仍 `滚动 0 px`）→ `stage9_win_bottom.png`（容器到底、链式滚整页到 1260 px）→ `stage9_win_page.png`（指针移出容器后整页到 1498 px 到底）、`build\stage9_window.log`（PiP 内窗口 stderr，24 行）
  - 阶段10：`build\stage10_js.log`（31 OK / 0 FAIL）、`build\stage10_dirty_events.log` / `stage10_dirty_js_gap.log`（477 / 0）、`build\stage10_dirty_overflow.log` / `stage10_dirty_scroll_top.log`（474 / 0，容器吃掉 4 / 容器没动 0）、`build\stage10_ui.log` / `stage10_tray.log`（33 / OK）、`build\stage10_frame.png`（247,074，hash 仍 `E4BD404D…2C0B3D`）、`stage10_events.png`（57,739）、`stage10_js_gap.png`（80,299）、`stage10_scroll.png`（76,722，新验收页离屏帧）、`build\stage10_win_start.png`（起窗：双 0 读数）→ `stage10_win_click.png`（点完按钮 `JS 写 scrollTop = 300，回读 300`）→ `stage10_win_wheel.png` / `stage10_win_bottom.png`（容器 900 px、事件 8 次、document 仍 0）→ `stage10_win_page.png` / `stage10_win_back.png`（容器到底链式滚整页、`document 收到 scroll 4 次`）、`build\stage10_window.log`（PiP 内窗口 stderr：`容器滚动 #N 脏区 27,111 424x224` + `DOM 重建 #N：变化 1 … 864x17`）、`build\hdr_click.png` / `hdr_bottom.png` / `hdr_page.png` / `hdr_back.png`（读数区 3 倍放大，肉眼核对数字用）
  - 阶段11：`build\stage11_js.log`（38 OK / 0 FAIL）、`build\stage11_dirty_events.log` / `stage11_dirty_js_gap.log`（477 / 0）、`build\stage11_dirty_overflow.log` / `stage11_dirty_scroll_top.log` / `stage11_dirty_geometry.log`（474 / 0，容器吃掉 4 / 容器没动 0）、`build\stage11_ui.log` / `stage11_tray.log`（33 / OK）、`build\stage11_frame.png`（247,074，hash 仍 `E4BD404D…C0B3D`）、`stage11_events.png`（57,739）、`stage11_js_gap.png`（80,299）、`stage11_scroll.png`（76,722）、`stage11_geometry.png`（80,347，新验收页离屏帧）、`build\stage11_win_1.png`（起窗：`容器 1120/220/142`、`页面 1553/700`、`还能滚 900 / 853`）→ `stage11_win_2.png`（容器 300 / 还能滚 600 / 进度条约 1/3）→ `stage11_win_3.png`（点按钮 `目标 450，回读 450，还能滚 450`）→ `stage11_win_4.png`（到底 900 / 还能滚 0 / 进度条满）→ `stage11_win_5.png`（链式滚整页 360，容器保持 900）→ `stage11_win_7.png`（整页回顶，容器仍 900/0）、`build\stage11_window.log`（PiP 内窗口 stderr 28 行：`容器滚动 #N 脏区 27,140 424x224` + `DOM 重建 #N：变化 1~2 … 864x354`）、`build\hdr11_start.png` / `hdr11_bottom.png` / `hdr11_top.png`（读数区 3 倍放大）
  - 阶段12 第一片（键盘）：`build\stage12_js.log`（46 OK / 0 FAIL）、`build\stage12_dirty_events.log` / `stage12_dirty_js_gap.log`（477 / 0）、`build\stage12_dirty_overflow.log` / `stage12_dirty_scroll_top.log` / `stage12_dirty_geometry.log` / `stage12_dirty_keyboard.log`（474 / 0）、`build\stage12_ui.log` / `stage12_tray.log`（33 / OK）、`build\stage12_frame.png`（247,074，hash 仍 `E4BD404D…C0B3D`）、`stage12_events.png`（57,739）、`stage12_js_gap.png`（80,299）、`stage12_scroll_top.png`（76,722）、`stage12_geometry.png`（80,347）、`stage12_keyboard.png`（70,762，新验收页离屏帧）、`build\stage12_win_1.png`（起窗：`还没按` / `0 次` / 历史空）→ `stage12_win_2.png`（按 a/b/Shift+c/Enter：`keyup "Enter"`、`keyCode 13`、`按下 5 / 抬起 5`、`preventDefault 1 次`、历史 `↓b ↑b ↓Shift ↓c ↑c ↑Shift ↓Enter ↑Enter`）→ `stage12_win_7.png`（按 a/1/F3/Backspace：`keyCode 114`/`8`）→ `stage12_win_9.png`（按 F5：页面归零、**连 ↑F5 都没有**）、`build\stage12_window.log`（PiP 内窗口 stderr：`未知键` 行数 0、`DOM 重建 #N：变化 1~5 … 脏区 16,29 868x249`）
  - 阶段12 第二片（焦点链）：`build\stage12b_js.log`（64 OK / 0 FAIL）、`build\stage12b_dirty_*.log`（七页 477/477/474/474/474/474/474，全 0 不一致）、`build\stage12b_focus.png`（68,339，新验收页离屏帧）、`build\stage12b_win_1.png`（起窗 `activeElement body`）→ `stage12b_win_2.png`（Tab：`activeElement a`、`focus 1 / blur 0`）→ `stage12b_win_3.png`（再 Tab：`activeElement b`、`keydown 目标 a`、`keydown "Tab" keyCode 9`）→ `stage12b_win_4.png`（按 x：`keydown 目标 b`、`x`/88）→ `stage12b_win_5.png`（Shift+Tab 回 A）→ `stage12b_win_6.png`（Esc：`activeElement body`、`blur:a`、`focus 3 / blur 3`）→ `stage12b_win_7.png`（关窗后桌面）、`build\stage12b_window.log`（19 行、`未知键` 0 行，三次重建脏区 `868x269` / `868x269` / **`192x36`**）
- 阶段12 第三片（`<input>` 值与光标）：`build\stage12c_js.log`（**81 OK / 0 FAIL**）、`build\stage12c_dirty_*.log`（八页 477/477/474/474/474/474/474/474，全 0 不一致）、`build\stage12c_ui.log`（33 OK）、`build\stage12c_tray.log`（OK）、`build\stage12c_input.log`、`build\stage12c_input.png`（**52,845**，`8E96F14F…DDCFED`，输入框 `abc` + 末尾光标线、第二框 `zzz`）、`build\stage12c_win_1.png`（起窗 `abc` / 光标 3/3）→ `stage12c_win_2.png`（按 x、y：`abcxy` / 5/5 / input 2）→ `stage12c_win_3.png`（Backspace：`abcx` / 4/4 / input 3）→ `stage12c_win_4.png`（Tab 到 `#t2`：**change 1**、光标线跟着挪）→ `stage12c_win_5.png`（Shift+Tab + z：`abcxz` / 5/5 / input 4，`#t2` 仍是 `zzz`）→ `stage12c_win_6.png`（按 left 落到小键盘 → 插入 `4`）、`build\stage12c_window.log`（无 `未知键` 行）、六张老基线复跑逐字节未变（`chk_events.png` / `chk_js_gap.png` / `chk_scroll_top.png` / `chk_geometry.png` / `chk_keyboard.png` / `chk_focus.png`）
- 阶段13 第二片（fetch / WinHTTP）：`build\stage13b_js.log`（**98 OK / 0 FAIL**，新增 6 条 fetch）、`build\stage13b_dirty_*.log`（八页 477/477/474×6，全 0 不一致，计数与上一片一致）、`build\stage13b_ui.log`（33 OK）、`build\stage13b_tray.log`（OK）、`build\stage13b_fetch_offline.png`（**70,223**，`B410D13E…B58D3D`，脱网两遍逐字节一致）、`build\stage13b_fetch.png`（**72,079**，`E2D450BB…8540F`，需本地 8123 服务器在跑）、`build\stage13b_srv_err.log`（服务器日志：`GET /fetch_data.json 200`、`POST /echo 501` = 方法与体确实发到了对端）、PiP 窗口态 `stage13b_win_1.png`（起窗）→ `stage13b_win_2.png`（提窗，`http: status = 200`）→ `stage13b_win_3.png`（`ctrl+q` 已退出）、`build\stage13b_window.log`、六张老基线 + input 复跑逐字节未变（`stage13b_chk_*.png`，证明补 `base_dir` 没改既排版）；HTTPS 单独验证 `probe_https.png`（example.com 200 / 正文 577 字节、含 `Example Domain`）
- 阶段13 第三片（sessionStorage + `storage` 事件 + `setInterval`）：`build\stage13c_js.log`（**109 OK / 0 FAIL**，新增 11 条：sessionStorage 5 / 跨实例 1 / storage 事件 2 / setInterval 3）、`build\stage13c_dirty_*.log`（八页 477/477/474×6，全 0 不一致）、`build\stage13c_ui.log`（33 OK）、`build\stage13c_tray.log`（OK）、`build\stage13c_storage_events.png`（**62,749**，`BFFCCAE1…033533C48`；离线一帧：代号随机、`localStorage.length = 1`、事件栏空）、八张老基线逐字节未变（`build\stage13c_chk_{events,js_gap,scroll_top,geometry,keyboard,focus,input,storage}.png`；其中 `storage` 那张仍是 67,498 / `2F49D89E…`，先把测试库恢复成 `persist = yes` 再拍）、PiP 双开 `build\stage13c_win_1.png`（窗口代号 `658079`，**收到 39 次**，`beat: 38 → 45`）→ `stage13c_win_2.png`（代号 `765612`，**收到 57 次**，最新一条 `beat: 63 → 57`——两个进程各自计数，后启动的那个计数更小，所以新值可能比旧值小），两实例各写各的 sessionStorage（2 条、互不可见）
- 阶段14（canvas 2D）：`build\stage14_js.log`（**122 OK / 0 FAIL**，新增 13 条：canvas 10 + 动画 4 之外还含渲染侧红像素计数）、`build\stage14_dirty_*.log`（八页 477/477/474×6，全 0 不一致）、`build\stage14_ui.log`（33 OK）、`build\stage14_tray.log`（OK）、**九张老基线逐字节一致**（`build\stage14_chk_{events,js_gap,scroll_top,geometry,keyboard,focus,input,storage,fetch_offline}.png`，SHA256 与阶段13c 完全相同——canvas 路径在无画布的页面上完全空转）、`build\stage14_full.png`（900×1200 离屏四卡片：基础图形 / rAF 动画 / 变换裁剪拼贴 / 像素读写，`d2: … clip=142/68/173/255 out=0/0/0/0`、`d3: r=231/76/60 g=39/174/96 b=46/134/193 w=120 dim=1x1`）、`build\stage14_first.png`（900×700 首屏两卡片）、PiP 窗口态 `build\stage14_pip_1.png`（`帧 450`，控制台 `[page] 重绘 #N 30,339 420x200（脏区）`）→ `stage14_pip_2.png`（3 秒后 `帧 1560`，圆点与黄色弧位置已变）→ `stage14_win.png`（`帧 4020`，每 30 帧一次 `DOM 重建 #K` 是页脚文本更新）
- 阶段15 第一片（标题跟随 + 滚动位置保持）：`build\stage15_js.log`（**130 OK / 0 FAIL**，新增 8 条：document.title 2 + 滚动恢复 6）、`build\stage15_dirty_*.log`（八页 477/477/474×6，全 0 不一致）、`build\stage15_ui.log`（33 OK）、`build\stage15_tray.log`（OK）、**九张老基线逐字节一致**（`build\stage15_chk_{events,js_gap,scroll_top,geometry,keyboard,focus,input,storage,fetch}.png`，SHA256 与阶段14 全同）、`build\stage15_title.png`（**65,353**，900×700 首屏：标题行 + 三按钮 + 段1~3）、PiP 窗口态 `build\stage15_pip_1.png`（起窗，标题栏 = 文档标题）→ `stage15_pip_2.png`（点「追加计数」：标题栏变 `#1`，控制台 `[main] 窗口标题更新为：… #1`）→ `stage15_pip_3.png`（滚三轮：顶栏 `滚动 1080 px`）→ `stage15_pip_4.png`（按 F5：仍停 1080，控制台 `[main] 已恢复滚动位置 1080 px`）
- 阶段15 第二片（blit-scroll + 多矩形脏区）：`build\stage15b_dirty_{events,js_gap,scroll_top,geometry,keyboard,focus,input,storage,blit}.log`（九页 **480/483/480×7 全 0 不一致**，每页尾行打出"多矩形：2 块脏区成立 1 次；blit：真搬 3/4 次"）、`build\stage15b_js.log`（130 OK / 0 FAIL）、`build\stage15b_ui.log`、`build\stage15b_tray.log`、`build\stage15b_chk_*.png` 九张（SHA256 与 `stage15_chk_*` 全同）、`build\stage15b_blit.png`（**70,899**，`tests\blit.html` 首屏 900×700）、PiP 窗口态 `build\stage15b_pip_1.png`（起窗：标题栏 `阶段15 · 滚动搬像素（blit-scroll）`、`滚动 0 px`）→ `stage15b_pip_2.png`（滚五格：控制台 `搬 60 px + 补条 60 px（blit-scroll #1）`、`搬 120 px + 补条 120 px（blit-scroll #3）`，顶栏 `滚动 600 px`，画面段4~7）
- 阶段15 第三片（多标签 + 拖拽打开）：`build\stage15c_tabs.log`（**25 条全通过**，末行 `标签数 = 6 / 上限 6`）、`build\stage15c_ui.log`（全部通过，标签条段实测 `58 px` / 两个矩形 `(6,35)-(197,56)`、`(200,35)-(391,56)` / 条底像素 `312A26`）、`build\stage15c_js.log`（130 OK）、`build\stage15c_tray.log`（通过）、`build\stage15c_dirty_*.log`（九页 483/482/479×6/480，全 0 不一致）、十张 `build\stage15c_chk_*.png`（SHA256 与 `stage15_chk_*` / `stage15b_blit.png` 全同）；PiP 窗口态 `build\stage15c_pip_1.png`（起窗单标签、无标签条）→ `stage15c_pip_3.png`（滚到 `滚动 180 px`）→ `stage15c_pip_4.png`（`Ctrl+T` 出标签条、`Ctrl+Tab` 回第一页仍 `滚动 180 px`）→ `stage15c_pip_17.png`（新标签页 `新标签页`、两标签并列）→ `stage15c_pip_18.png`（`Ctrl+W` 关掉、标签条消失、标题回文档标题，控制台 `[main] 关闭标签 → 剩 1 个`）→ `stage15c_pip_drop2.png`（`--test-drop`：`[main] 自检：压入一条 SDL_EVENT_DROP_FILE` → `拖入的文件已开成新标签（共 2 个）`，标题 `阶段15 第二片：滚动搬像素（blit-scroll）`、文档 2410 px）、`build\stage15c_keydbg.png`（临时按键日志：`Ctrl+W` 的 `key=119(0x77) mod=0x10C0` 确实到了窗口，证明问题不在输入而在没人消费）；`build\stage15c_pip_drop1.png` 是**反证**——`cu.drag` 把桌面 `ui.html` 拖进窗口，SDL 一条事件都没收到，所以"真手拖"仍未验；体积 9,961,998 字节（63.34%）
- 阶段15 第四片（菜单条带脏区 + 自绘托盘图标）：`build\stage15d_ui.log`（**49 条全通过**，含 `开面板脏区 = (0,0)-(900,32)`、`收面板脏区 = (0,0)-(900,132)（原面板底边 132）`）、`build\stage15d_tray.log`（通过：`ICO 容器 = 17542 字节`、4 张条目与 DIB 头全 OK、`48px 取样（自顶向下第 36 行）= B247 G244 R242 A255`、`OK 自绘图标 → HICON（16x16）`、`OK Shell_NotifyIcon(NIM_ADD)`）、`build\mini-ele.ico`（**17,542**，16/24/32/48 四张，自检落盘）、`build\stage15d_js.log`（130 OK）、`build\stage15d_tabs.log`（全部通过）、`build\stage15d_dirty_*.log`（九页 483/482/479×6/480，全 0 不一致）、十张 `build\stage15d_chk_*.png`（SHA256 与 `stage15c_chk_*` 全 SAME）；窗口态 `build\stage15d_win_open.png`（点"文件"展开三行面板：打开本地 HTML… (Ctrl+O) / 重新载入 (F5) / 退出 (Ctrl+Q)）→ `stage15d_win_close.png`（收起后 `阶段4` 标题区完好、无残影），`build\stage15d_pip6.log` 里 `重绘 #3 0,0 900x32（脏区）` → `重绘 #4 0,0 900x132（脏区）`，**一条 `900x700` 都没有**；托盘图标样貌 `build\stage15d_tray_icon_render.png`（把 `.ico` 的 48 px 条目用 GDI+ 读出来放大 4×），另有 `build\stage15d_taskbar_zoom.png` / `stage15d_tray_zoom2.png`（通知区 4×/6× 放大）与 `stage15d_tray_popup*.png`（**反证**：PiP 里点 `^` 展开的溢出浮层抓不到，通知区里的图标没拍到，同第三片的 OS 拖拽）；体积 9,978,894 字节（63.44%）
- 阶段16 第一片（Unicode / IME + 码点光标）：`build\stage16a_js.log`（**138 OK / 0 FAIL**，新增 8 条：中文插入 / 码点光标 5 / 逐码点退格 / ← 跨中文字符 / é / `selectionStart=2` 插 X / 未聚焦回退码点 2 / `i8`）、`build\stage16a_ui.log`（49 OK）、`build\stage16a_tabs.log`（22 条）、`build\stage16a_tray.log`（`ICO 容器 = 17542 字节`，通过）、`build\stage16a_dirty_*.log`（九页 483/482/479×6/480，全 0 不一致）、十张 `build\stage16a_chk_*.png`（SHA256 与 `stage15d_chk_*` 全 SAME）、`build\stage16a_text.png`（**66,879**，`tests\text.html` 首屏 900×700：`你好ab` + 四行读数）、`build\stage16a_preedit.png`（`--ime-demo zhong` 的离屏组合态：`你好ab` + 光标 + 带蓝下划线的 `zhong`，读数仍 `值：你好ab`、`input 事件：0 次`）；窗口态 `build\stage16a_win_cn.png`（注入「中文」→ `你好ab中文`、光标 6/6、input 2 次，控制台两条 `DOM 重建`）→ `stage16a_win_ascii.png`（`Shift+a` 出大写 `A` + 按一次 `x` 只得一个，8/8、input 4，日志 `[ime] 按键给的是 'a'，TEXT_INPUT 给的是 'A' → 按后者纠正大小写`）→ `stage16a_win_emoji.png`（emoji → `光标（码点）6 / 值长度 7`，i.e. 码点与 UTF-16 码元差 1）→ `stage16a_win_emoji_del.png`（退格一次整颗消失 → 5/5、input 9 次）；组合态反证 `build\stage16a_pip_12.png`（微软拼音候选条 `1中 2种 3钟…` 弹出、`值：你好ab` 不动）+ `build\stage16a_pip2.log`（全文 15 行，**一条 `TEXT_EDITING` 都没有**，只有 `[ime] 焦点进入输入框 → 打开 SDL 文本输入`）；体积 9,987,598 字节（63.5%）
- 阶段16 第二片（点击聚焦 + 点选落点 + 选区）：`build\stage16b_js.log`（**166 OK / 0 FAIL**，新增 28 条：点击聚焦与 `activeElement` / 点最左=码点 0 / 点右侧空白=末尾 6 / 点中间落在 0~6 之间 / `Shift+←` 两次=[4,6] 且原文 `ef` / 不带 Shift 移动清选区且光标落选区左端 / `Ctrl+A`=[0,6] / 有选区打字顶掉整段（`abcdef`→`Q`）/ `setSelectionRange(1,4)`=`bcd` / Backspace 删整段（`→aef`）/ Delete 删整段（`→f`）/ `select()`=0-1 / 拖动=[0,6] 原文 `abcdef` / 拖回原处选区塌掉 / 点框外失焦）、`build\stage16b_ui.log`（49 OK）、`build\stage16b_tabs.log`（22 OK）、`build\stage16b_tray.log`（`ICO 容器 = 17542 字节`，通过）、`build\stage16b_dirty_*.log`（九页 483/482/479×6/480，全 0 不一致）、十张 `build\stage16b_chk_*.png` 与 `stage15d_chk_*` **九张 SHA 全 SAME**（`input.png` 52,845 → **52,825**，唯一变化就是光标从"文字右边 8 px"挪回紧贴文字末尾——`get_placement()` 是内容盒，此前多补了一遍 border+padding）、`build\stage16b_select.png`（**71,689**，900×700 离屏：`你好abcdef` + 浅蓝选区盖住末尾 `ef` + 五行读数"选区 6-8 / 光标 8 / input 0 次 / 拖动 0"）、`build\stage16b_select_zoom.png`（3× 放大：选中的 `ef` 在浅蓝底上**仍然看得见**、光标紧贴其后）；窗口态 `build\stage16b_pip_1.png`（起窗，首帧就带选区）→ `stage16b_pip_2.png`（点框左端：选区塌成 0-0、光标 0）→ `stage16b_pip_5.png`（`Ctrl+A`：`选区 0-8`、整段浅蓝底且字清晰）→ `stage16b_pip_mid.png`（点文字中段：光标 2，按 x 落点）→ `stage16b_pip_blur.png`（点框外：光标线消失、读数回落到末尾 8，失焦）；重跑复核 `build\stage16b_pip_recheck_{left,ctrla,mid2,blur}.png`（同一页再取一次：0 / 0-8 / 2 / 8）；反证 `build\stage16b_pip_drag.png`（`cu.drag` 拖动后读数仍 0-0——CU 只 warp 指针、不发 MOTION，所以"真手拖"这一段只有离屏自检覆盖）；体积 9,998,862 字节（63.6%）
- 阶段17 第一片（外链 `<script src>` + 异常 stack）：`build\stage17a_script_src.png`（**34,257**，`tests\script_src.html` 900×400 离屏：`外链 1：2 + 3 = 5` / `内联脚本读到：外链一设的全局变量`，第三段 `type="module"` 只留日志）、`build\stage17a_script_src.log`（stderr 三行：`跳过 type="module" 脚本（ESM 尚未接入）` / `执行了 2 段脚本（内联 1 / 外链 1），DOM 变更 = 是` / `跳过 1 段脚本`）、`build\stage17a_vue_probe.log`（探路证据：内联 `vue.global.prod.js` 157,924 字节后 `[js] 脚本执行出错：TypeError: not a function` + `at <anonymous> (<script>:9:15854)` → `[probe] Vue 版本 = 未定义`）、`build\probe_vue.png`（**32,377**，只有标题条、`#app` 空白）；定位到 `vue.runtime.global.js` L10437 `const templateContainer = doc && doc.createElement("template")`（模块顶层就调 `document.createElement`，而这台引擎的 `document` 只有 `getElementById/querySelector/addEventListener/removeEventListener`）；回归：`--selftest-js` **166 OK / 0 FAIL**、`--selftest-ui` 49、`--selftest-tabs` 22、`--selftest-tray` 通过（`ICO 容器 = 17542 字节`）、九页 dirty 483/482/479×6/480 全 0 不一致、十张 `stage17a_chk_*.png` 与 `stage16b_chk_*` **全 SHA SAME**；体积 **10,002,446** 字节（63.6%）
- 阶段17 第二片（DOM 核心 API）：`build\stage17b_dom_core.png`（**51,349**，`tests\dom_core.html` 900×780 离屏：`Vue 3 挂载后按状态增删` 标题 + 四条带「删」的 `<li>` + 块级「加一项」「删最后一项」+ 两行读数）、`build\stage17b_script_src.png`（**34,257**，第一片验收页复跑，逐字节未变）；控制台三轮读数 `[dom_core] 版本 = 3.5.13` / `子节点 5｜innerHTML 59→16｜template 1` / `Vue patch 后 6 个 <li>：?/乙/丙/丁/戊/?`（两端的 `?` 是 Vue 的锚点占位节点，删「甲」+ 追加「丁」「戊」都落了地）；回归：`--selftest-js` **166 OK / 0 FAIL**、`--selftest-ui` 49、`--selftest-tabs` 22、`--selftest-tray` 通过（`ICO 容器 = 17542 字节`）、九页 dirty **483/482/479×6/480 全 0 不一致**、十张 `stage17b_chk_*.png` 与 `stage16b_chk_*` **全 SHA SAME**（57739/80299/76722/80347/70762/68339/52825/67498/70223/70899）；窗口态 `build\stage17b_win_a.png`（起窗：4 条 `<li>` + "（还没点过）"、文档 340 px）→ `stage17b_win_b.png`（连点「加一项」两次：6 条、`已点 2 次`、文档 378 px）→ `stage17b_win_c.png`（第三次：7 条、`已点 3 次`、文档 397 px）→ `stage17b_win_d.png`（点「删最后一项」：回到 6 条、`已点 4 次`、文档 378 px）——「点 → Vue handler → 改 state → 微任务 flush → patch DOM → 重建 → 只重画变了的盒子」整条链路在真窗口里通；命中测试旁证 `build\stage17b_probe_1.png`（`[js] [probe] 探针就绪，按钮 = BUTTON#b`）→ `stage17b_probe_2.png`（点一下：`mousedown target=BUTTON#b` / `mouseup target=BUTTON#b` / `按钮 click #1` / `document click target=BUTTON#b` / `DOM 重建 #1: 变化 1` / `重绘 #2 14,94 592x17（脏区）`，页面上 `按钮被点了 1 次`）；体积 **10,019,342** 字节（63.7%）
- 阶段17 第三片（ESM：`<script type="module">` + 静态 `import`）：`build\stage17c_esm.png`（**35,171**，`tests\esm_vue.html` 900×520 离屏：`ESM 版 Vue 3` 标题 + 三项 `<li>` + 三行读数）——控制台 `[esm] classic 脚本执行完毕` → `[esm] module 脚本开始（classic 的全局 = 经典脚本先跑）` → `[esm] sum(2,3) = 5｜tag = esm_lib.js｜deep = 42`（`deep` 来自 `esm_lib2.js`，即相对 import 又往下走了一层）→ `[esm] patch 后 li 数 = 3`；汇总行 `执行了 2 段脚本（classic 1 / module 1，其中外链 0），DOM 变更 = 是`。失败路径 `build\stage17c_esm_fail.png`（**36,723**，`tests\esm_fail.html` 900×300）：裸模块名 `ReferenceError: 裸模块名「vue」暂不支持（没有 import map）：请写成 ./xxx.js 或绝对路径`、缺文件 `模块读取失败（C:/…/tests/vendor/nope.js）：fetch：打不开本地文件 …（错误 2）`、网络模块 `网络模块暂不支持（只读本地文件）：https://…`——三条都在控制台可见，且末尾的 classic 照常执行（`执行了 4 段脚本（classic 1 / module 3）`）。窗口态 `build\stage17c_win_esm.png`（620×420，标题栏 `阶段17 第三片：ESM 模块（classic 先跑 / module 后跑）`、顶栏 `620 x 420 文档 223 px 滚动 0 px`、画面与离屏一致、控制台同一串日志）。回归：`--selftest-js` **166 OK**、`--selftest-ui` 49、`--selftest-tabs` 22、`--selftest-tray` 通过（`ICO 容器 = 17542 字节`）、九页 dirty **483/482/479×6/480 全 0 不一致**、十张 `stage17c_chk_*.png` 与 `stage16b_chk_*` **全 SHA SAME**、`stage17c_dom_core.png` 与 `stage17b_dom_core.png` **同 SHA**（51,349）、`stage17c_script_src.png` 与 `stage17a/b_script_src.png` **同 SHA**（34,257）；体积 10,019,342 → **10,029,070** 字节（+9,728，63.8%）
- 阶段17 第四片（查询与几何）：`build\stage17d_query_geo.png`（**63,636**，`tests\query_geometry.html` 900×700 离屏：三块读数在最上面 + 被查的树 + 容器滚动区）——控制台 `[qg] 选择器 17 项通过，0 项失败`、`[qg] 汇总：24 项断言通过，0 项失败`；几何读数 `pick rect: left=24 top=262 w=852 h=13 right=876 bottom=275`、`滚动 200 后 pick rect.top = 62（offsetTop 仍 262）`、`scrollIntoView: scrollTop 200 -> 285（#go.offsetTop = 304，被 scroll_max 285 夹住）`、`容器滚动 60 px：子元素 rect.top 107 -> 47（对），offsetTop 392 -> 332（浏览器应不变，本工程跟随）`；失败路径 `选择器解析失败：:::` / `：>>>` 既打印又不炸。行内命中旁证 `tests\inline_hit.html`：`build\stage17d_inline_hit_off.png`（**18,355**，700×320 离屏，含 `#ff00ff` 校准块）→ 窗口态 `build\stage17d_win_hit_0.png`（起窗：标题栏 `阶段17 第四片：行内小按钮命中探针`、顶栏 `700 x 320 文档 199 px 滚动 0 px`）→ `stage17d_win_hit_1.png` / `stage17d_win_hit_2.png`（点第 1/2 行的行内小按钮），`build\qg_click.log` 里 `[hit] 行内小按钮 #1 被点中` ×2、`#2 被点中` ×1；坐标不是靠窗口矩形估的，是用校准块的像素位置反算（页面 `left=10 top=59` → 截图 `620,415`，`dx=610 dy=356`）。回归：`--selftest-js` **166 OK**、`--selftest-ui` 49、`--selftest-tabs` 22、`--selftest-tray` 通过（`ICO 容器 = 17542 字节`）、十页 dirty **483/482/479×7/480 全 0 不一致**、十张 `stage17d_chk_*.png` 与 `stage16b_chk_*` **全 SHA SAME**、`stage17d_dom_core.png`（51,349）/ `stage17d_script_src.png`（34,257）/ `stage17d_esm.png`（35,171）与 `stage17c_*` **全同 SHA**；体积 10,029,070 → **10,283,022** 字节（**+253,952**，65.4%）
- 阶段17 第五片（属性家族）：`build\stage17e_attrs.png`（**46,996**，`tests\attrs.html` 900×700 离屏，文档 436 px：三块读数 + 被改的元素 + `前 / 头宿主中尾尾 / 后` + 替换出来的 `新`）——控制台 `[attrs] 属性 13 项通过，0 项失败` → `[attrs] classList / dataset 33 项通过，0 项失败`（累计）→ `[attrs] outerHTML / insertAdjacent 48 项通过，0 项失败`（累计）→ `[attrs] 汇总：48 项断言通过，0 项失败`。本片两次"先卡死再改对"都留了凭据：①`outerHTML =` 死循环——`insert 1..N: child=<同一指针>`（Lexbor 的 `lxb_dom_node_insert_before` 是裸链接、`lxb_html_document_parse_fragment` 返回的是上下文元素而不是 fragment），修法改成 `dom_insert` / `dom_move_children` 并把 `insertBefore` / `replaceChild` 一并纠正；②`setAttribute('hidden','')` 加不上——`set_attr_string` 把"读到空串"当"值没变"，改成先 `has_attr` 再比值。回归：`--selftest-js` **166 OK**、`--selftest-ui` 49、`--selftest-tabs` 22、`--selftest-tray` 通过（`ICO 容器 = 17542 字节`）、十页 dirty **483/482/479×7/480 全 0 不一致**、十张 `stage17e_chk_*.png` 与 `stage16b_chk_*` **全 SHA SAME**、`stage17e_dom_core.png`（51,349）/ `stage17e_script_src.png`（34,257）/ `stage17e_esm.png`（35,171）/ `stage17e_query_geo.png`（63,636）与 `stage17b/17a/17c/17d` **全同 SHA**（Vue 挂载页同 SHA 也说明"把 `insertBefore` 改成先摘再插"没有改变可见行为）；体积 10,283,022 → **10,305,038** 字节（+22,016，65.5%）
- 阶段17 第六片（异步与观察者）：`build\stage17f_async.png`（**151,064**，`tests\async_observe.html` 900×700 离屏，文档 407 px：三行读数 + 37 条逐项结果）——控制台 `[async] 累计：37 项通过，0 项失败` / `[async] 汇总：37 项断言通过，0 项失败`。断言分组：A 微任务 5（同步先于微任务、同检查点排完、微任务里再排的同批、`setTimeout` 未跑、`Promise.then` 同批）/ B 观察者 16（回调恰一次、`takeRecords` 同步有记录且再取为空、`addedNodes` 指向新元素、三类记录齐、`attributeName`、`attributeOldValue`、`characterDataOldValue`、第二参数是 observer 自己、一批 8 条以上、`innerHTML` 一条同时带 added+removed、`disconnect` 后静默、一 observer 两目标都生效、`removedNodes` 出现过 `n2`、无 `subtree` 不报）/ C 事件 13（冒泡 `inner→host→doc`、`detail`、返回 true/false、`target`、`bubbles` 默认 false、`preventDefault` 与 `defaultPrevented`、`stopPropagation` 只留目标、`document.dispatchEvent`、`Event` 的 `detail`/`bubbles`、构造 options、分离节点可派发、`cancelable=false` 时空操作）/ D+E+F 3。本片两个真坑：① observer 的 `callback` 与 `self` 被 C 双持 → **double free**，退出路径崩（`-1073741819`），改成"回调挂 `self.__mocb`、C 只持 `self`、销毁时先 `engine=nullptr` 再 `FreeValue(self)`"；② 选项被写成 observer 全局一份，第二次 `observe` 别的节点把第一套冲掉（B15），改成 `mut_target` 每目标一套。回归：`--selftest-js` **166 OK**、`--selftest-ui` 49、`--selftest-tabs` 22、`--selftest-tray` 通过、十页 dirty **483/482/479×7/480 全 0 不一致**、十张 `stage17f_chk_*.png` 与 `stage16b_chk_*` **全 SHA SAME**、`stage17f_attrs.png`（46,996）与 `stage17e_attrs.png` **同 SHA**（`attrs.html` 仍 48/0）；体积 10,305,038 → **10,328,590** 字节（+23,552，65.7%，余量 ≈ 5.15 MB）
- 阶段17 第七片（动态 import / import map / 命中与滚动 / NamedNodeMap）：`build\stage17g_api.png`（**120,346**，`tests\modern_api.html` 900×700 离屏，文档 2165 px：`读数 通过 39 项，失败 0 项` + 39 条逐项结果）——控制台 `[js] import map：1 个裸模块名已登记` → `[modern] 汇总：通过 39 项，失败 0 项`。断言分组：A 命中 3（探针中心命中内层 `#probeText`、空白处不抛、滚动 900 后按 rect 算出的点仍命中 `#lower`）/ B 滚动 7（`scrollTo` 300、`pageYOffset` 同值、`scrollX`·`pageXOffset` 恒 0、`scrollBy -120` → 180、`scrollTo({top:60})` → 60、负值夹 0、滚动后命中跟随视口）/ C NamedNodeMap 11（不是数组、`length` 活、`[0]` 有 name/value、`getNamedItem`、`item(0)` 同口径、`setAttribute` 后 map 变长、`setNamedItem` 写进 DOM、`removeNamedItem` 真删、方法齐）/ D 插入 7（`beforeend` 成末子、返回值同一对象、搬家不复制、`beforebegin`/`afterend` 邻接、祖先给 null、非法位置给 null）/ E 模板 5（`outerHTML` 带外壳、含 `<span class="tx">T</span>`、含 `<!-- c -->`、`content` 2 个子、首子 SPAN）/ F 模块 5（静态 `import {tag,twice} from "mymod"`：`tag=mod-ok`、`twice(21)=42`；`import("mymod")` 兑现且同一份导出：`twice(50)=100`）/ G 汇总 1。本片三个真坑：① 页面 `<template>` 一直是空壳（Lexbor 把内容放在 `lxb_html_template_element_t::content`，旁表只给 `createElement(template)` 填过，`collect_template_fragments` 补登记）；② 注释序列化恒为 `<!---->`（`lexbor_node_text` 只认 TEXT/CDATA，改读 `character_data.data`）；③ `insertAdjacentElement` 返回值不是入参对象（分离节点不进包装缓存，改 `JS_DupValue(ctx, argv[1])`）。回归：`--selftest-js` **166 OK / 0 FAIL**、`--selftest-ui` 49、`--selftest-tabs` 22、`--selftest-tray` 通过（`ICO 容器 = 17542 字节`）、十页 dirty **483/482/479×7/480 全 0 不一致**、十张 `stage17g_chk_*.png` 与 `stage16b_chk_*` **全 SHA SAME**、`stage17g_attrs.png`（46,996）与 `stage17e_attrs.png` **同 SHA**（`attrs.html` 仍 48/0）、`stage17g_esm.png`（35,171）与 `stage17e_esm.png` **同 SHA**；体积 10,328,590 → **10,339,342** 字节（+10,752，65.7%，余量 ≈ 5.14 MB）
- 阶段17 第八片（`elementsFromPoint` / `caretPositionFromPoint` / classList 迭代 / tagName 大写 / import scopes）：`build\stage17h_api.png`（**131,570**，`tests\modern_api2.html` 900×700 离屏，文档 669 px：`读数 通过 26 项，失败 0 项` + 26 条逐项结果）——控制台 `[js] import map：1 个裸模块名、1 个 scope 已登记` → `[modern2] 汇总：通过 26 项，失败 0 项`。断言分组：A 命中栈 5（`elementsFromPoint` 是数组、首项与 `elementFromPoint` 同一对象、链上有探针、body 排在探针之后、空白处给数组不抛）/ B caret 5（编辑框给对象、带 offsetNode 与数字 offset、靠右 offset 更大 `0 → 6`、右端落在末尾附近、空白处 null 或 offset 0）/ C classList 迭代 6（`[...classList]` 展开两词、`values().next()` 依次交付、`keys()` 给数字下标、`entries()` 给 `[0,"alpha"]`/`[1,"beta"]`、`forEach` 收到 `(词, 下标, list)`、加词后迭代器读到活视图）/ D tagName 3（`DIV`、`nodeName` 同为大写、`createElement("span").tagName === "SPAN"`）/ E 模块 6（`scopes["./sub/"]` 让子目录模块的裸名 `scoped` 命中、`scopedTwice === 14`、顶层 `imports` 仍回落、函数可用、同一 spec 两次动态 `import` 是同一模块对象、动态 import 子目录模块拿到同一份导出）/ G 汇总 1。本片三个真坑：① **import map 的值是相对页面 base URL 解析的，不是相对引用方模块**——照第七片的写法会落到 `tests/sub/modern_mod.js`（读不到文件），改成解析时按页面目录折绝对路径；② `classList[Symbol.iterator]` 的符号键挂不上去（QuickJS 的 C 属性 API 只吃 atom），改成**一段固定 JS 造迭代器并给 proto 挂 `Symbol.iterator`**，工厂按引擎缓存；③ `caretPositionFromPoint` 在非编辑元素上没有逐字宽度可反查，退化为首个文本节点 + offset 0（边界写进 README / ROADMAP）。回归：`--selftest-js` **166 OK / 0 FAIL**（顺带把 canvas 自检的 `ctx.canvas.tagName` 期望从小写改为 `CANVAS`）、`--selftest-ui` 49、`--selftest-tabs` 22、`--selftest-tray` 通过（`ICO 容器 = 17542 字节`）、十页 dirty **483/482/479×7/480 全 0 不一致**、十张 `stage17h_chk_*.png` 与 `stage16b_chk_*` **全 SHA SAME**、`stage17h_attrs.png`（46,996）与 `stage17e_attrs.png` **同 SHA**（`attrs.html` 仍 48/0）、`stage17h_esm.png`（35,171）与 `stage17e_esm.png` **同 SHA**；体积 10,339,342 → **10,356,238** 字节（+16,896，65.8%，余量 ≈ 5.12 MB）
- 阶段17 第九片（网络脚本 / 网络模块 / classList 错误语义 / offsetParent + getClientRects）：`build\stage17i_net.png`（**79,510**，`tests\net_api.html` 900×700 离屏，文档 340 px：12 条逐项结果）——控制台 `[net] 汇总：通过 12 项，失败 0 项`。断言分组：A 网络 3（`http://127.0.0.1:8000/net_classic.js` 的全局赋值已生效、`import "http://…/net_mod.js"` 可加载、模块内 `import "./net_mod_dep.js"` 按 URL 相对解析得到 `dep-ok/4`）/ B classList 5（空 token → `SyntaxError`、`add("a b")` → `InvalidCharacterError`、`contains(" ")` 与 `toggle("a\tb")` 同校验、合法多 token 仍可用）/ C 几何 4（`getClientRects()` 至少一项且宽高 > 0、`offsetParent` 是祖先元素、根元素 `offsetParent === null`）。本片三个真坑：① `mini_ele_file_request` 的 `do_file()` 只认本地路径，会把 `http://…` 当文件名去 fopen——网络脚本/模块改用 `mini_ele_http_request`，并规定非 2xx 一律不执行（404 页的 HTML 不会被当 JS 编译）；② 网络模块的相对 import 不能掉进 `path_resolve`，新增最小 `url_resolve`（origin + 目录 + `.`/`..` 段折叠）；③ `classList.add("a b")` 以前会按空格拆成两个词，浏览器其实抛 `InvalidCharacterError`，改成先整批校验再落库。回归：`--selftest-js` **166 OK / 0 FAIL**、`--selftest-ui` 49、`--selftest-tabs` 22、`--selftest-tray` 通过（`ICO 容器 = 17542 字节`）、十页 dirty **483/482/479×7/480 全 0 不一致**、十张 `stage17i_chk_*.png` 与 `stage16b_chk_*` **全 SHA SAME**、`stage17i_attrs.png`（46,996）与 `stage17e_attrs.png` **同 SHA**（`attrs.html` 仍 48/0）、`stage17i_esm.png`（35,171）与 `stage17e_esm.png` **同 SHA**、`stage17i_api7.png` 与 `stage17i_api8.png` 复跑仍 39/0 与 26/0；体积 10,356,238 → **10,361,870** 字节（+5,632，65.9%，余量 ≈ 5.12 MB）
- 阶段17 第十片（`getComputedStyle`）：`build\stage17j_computed.png`（**900×700** 离屏，`tests\computed_api.html` 900×700，文档 490 px：`通过 28 项，失败 0 项` + 28 条逐项结果）——控制台 `[computed] 汇总：通过 28 项，失败 0 项`。断言分组：A 基础读取 19（返回对象、display=flex、color=rgb(18, 52, 86)、背景 rgb(255, 0, 0)、fontSize=20px、width=200px、height=40px、paddingLeft/Top、marginTop、borderTopWidth、position=relative、left=5px、zIndex=3、textAlign=center、lineHeight=30px、`getPropertyValue("font-size")` 与属性同值、font-family 给空串、未知属性给空串）/ B 快照语义 2（改 `style.color` 后旧对象仍是旧值、重新调用读到新值）/ C 无内联样式元素 1 / D 样式表来源 4（inline-block、rgb(0, 170, 102)、12px、marginLeft=7px，证明宿主那条路独立可用）/ E 不支持项 2（opacity=1、transform=none）。本片三个真坑：① litehtml `css_length::to_string()` 是调试格式 `200.000000(px)`，浏览器口径是 `200px`，改成按 `val()+units()` 自己拼（预定义值给 `auto`、百分比给 `50%`）；② 改 `style` 后立刻读，litehtml 还没重建，读到的仍是旧计算值——JS 层先查元素 `style` 属性的声明，有声明就盖过宿主值（颜色把 `#123456`/`#abc` 归一成 `rgb(...)`），与浏览器的"立刻可见"对齐；③ `font-family` / `font-weight` / `opacity` / `transform` 在 litehtml 里没有 getter（R1 不改库），前两个给空串，后两个按"渲染事实"给 `1` / `none`。回归：`--selftest-js` **166 OK / 0 FAIL**、`--selftest-ui` 49、`--selftest-tabs` 22、`--selftest-tray` 通过（`ICO 容器 = 17542 字节`）、十页 dirty **483/482/479×7/480 全 0 不一致**、十张 `stage17j_chk_*.png` 与 `stage16b_chk_*` **全 SHA SAME**、`stage17j_attrs.png`（46,996）与 `stage17e_attrs.png` **同 SHA**（attrs 48/0）、`stage17j_esm.png`（35,171）同 SHA、`stage17j_api7.png`（130,728，39/0）与 `stage17j_api8.png`（131,570，26/0）同 SHA、`stage17j_net.png`（79,510，12/0，需本地 `python -m http.server 8000`）同 SHA；体积 10,361,870 → **10,366,478** 字节（+4,608，65.9%，余量 ≈ 5.11 MB）
- 阶段17 第十二片（`contenteditable` / 表单约束 / 剪贴板 / 双击三击）：`build\stage17l_edit.png`（**114,616**，`tests\contenteditable_api.html` 900×760 离屏，文档 488 px：`通过 20 项，失败 0 项`）——断言分组 A 9（`contentEditable` / `isContentEditable` / 空属性归一 / `plaintext-only` / `false` / 无属性 `inherit` / `getAttribute`）、B 4（`readonly` / `disabled` 布尔属性存在且值不变）、C 4（`maxlength` / `TEXTAREA` / 两行文本 / `tabIndex`）、D 3（contenteditable 初值 / `textContent` 写回 / Range 选整棵）。宿主侧 `--selftest-js` 166 → **181**（+15：点 contenteditable 聚焦、打字/退格/input 计数、Tab 到 textarea、Enter 换行、↑ 跨行同列、readonly 拒改、maxlength 到顶与超限、双击选词、三击选行）。顺带修掉 Lexbor 布尔属性 `value=NULL` 被判"不存在"的老 bug（`getAttribute('readonly')` 从此给空串）。回归：`--selftest-ui` 49、`--selftest-tabs` 22、托盘 `ICO 容器 = 17542 字节`、十页 dirty **483/482/479×7/480 全 0 不一致**、十张 `stage17l_chk_*.png` 与 `stage16b_chk_*` **全 SHA SAME**；体积 10,393,102 → **10,404,878** 字节（+11,776，66.1%，余量 ≈ 5.08 MB）
- 阶段17 第十三片（`ResizeObserver` / `IntersectionObserver`）：`build\stage17m_observers.png`（**100,796**，`tests\observers_api.html` 900×760 离屏，文档 1,444 px：`通过 20 项，失败 0 项`）——A 组 9（构造器 / 首轮两条 entry / `contentRect` 宽高 / 尺寸不变不重复 / 第二条 300 宽 / `unobserve` / `disconnect`）、B 组 9（构造器 / 视口内 true / ratio=1 / `rootBounds` / `boundingClientRect` / 视口外 false / ratio=0 / `takeRecords` / `disconnect`）、C 组 2（`rootMargin` / `threshold` 数组）。宿主侧 `--selftest-js` 181 → **185**（+4：轮询读数、重建后新宽 300、两次交付、视口内 true）。回归：`--selftest-ui` 49、`--selftest-tabs` 22、托盘 ICO 17,542 字节、十页 dirty **483/482/479×7/480 全 0 不一致**、十张 `stage17n_chk_*.png` 与 `stage16b_chk_*` **全 SHA SAME**；体积 10,404,878 → **10,411,022** 字节（+6,144，66.2%，余量 ≈ 5.07 MB）
- 阶段17 第十四·十五片（Custom Elements / Shadow DOM / tabIndex 写入 / 页面级 Selection 剪贴板）：`build\stage17n_wc.png`（**169,775**，`tests\webcomponents_api.html` 900×760 离屏，文档 666 px：`通过 34 项，失败 0 项`）——A 6（注册表拿回构造器 / 解析期升级 `instanceof` / 构造器自有字段 / connectedCallback / 元素方法仍在 / `instanceof HTMLElement`）、B 8（`createElement` 升级 / 未连接不回调 / 插入回调 / `setAttribute` 与 `removeAttribute` 的 `attributeChangedCallback` 旧新值 / 未观察属性不触发 / `removeChild` 断开 / 仍能 `appendChild`）、C 5（重复 define / 非法名 / 后定义升级 / `whenDefined` 返回 Promise / `upgrade` 扫子树）、D 10（`attachShadow` / `shadowRoot` / host·mode / `innerHTML` / `querySelector` / `appendChild` / 容器挂进宿主 / `children` / 重复 attach / closed 为 null）、E 2（slot 存在、可查兄弟）、F 3（`tabIndex` 写 2、写 -1、默认 -1）。页面级 Selection 的纯文本接口 `page_selection_text()` 也已接上，`Ctrl+C` 在编辑框无选区时回落到 `window.getSelection()`。回归：十页 dirty 全 0、十张基线全 SAME、ESM Vue 页 `stage17n_esm.png`（35,171）与 `stage17j_esm.png` 同 SHA；体积 10,411,022 → **10,419,726** 字节（合计 +14,848，66.2%，余量 5,308,914 ≈ 5.06 MB）
- 阶段17 第十一片（`Range` / `Selection`）：`build\stage17k_range.png`（**900×760** 离屏，`tests\range_api.html`，文档 712 px：`通过 34 项，失败 0 项` + 34 条逐项结果）——控制台 `[range] 汇总：通过 34 项，失败 0 项`。断言分组：A 基本边界 5 / B 折叠 3 / C 跨元素 3 / D cloneRange 1 / E compareBoundaryPoints 2 / F deleteContents 2 / G insertNode 3 / H extractContents 2 / I cloneContents 2 / J Selection 11。实现边界：不画选区高亮；`deleteContents` / `cloneContents` / `extractContents` 只处理文本段，元素子树不搬；`surroundContents` 近似；Selection 方向恒为 start→end；偏移按码点。回归：`--selftest-js` 166 / 0、`--selftest-ui` 49、`--selftest-tabs` 22、托盘 `ICO 容器 = 17542 字节`、十页 dirty **483/482/479×7/480 全 0 不一致**、十张 `stage17k_chk_*.png` 与 `stage16b_chk_*` **全 SHA SAME**；体积 10,366,478 → **10,393,102** 字节（+26,624，66.1%，余量 ≈ 5.09 MB）

- 阶段17 第十六片（真实 Vue + Element Plus 后台页准入）：`tests\corpus\vue-admin`（Vue 3.5 + Vue Router 4.5 + Element Plus 2.14 + Vite 5.4 production build）；`build\stage17o_corpus.png`（1100×1000：侧栏 + 四个统计卡 + 8 行 Element Plus 表格 + 分页 + 弹窗/表单/新增行 + 路由/设置页；smoke **10/10**）。引擎补 `MutationObserver.observe(document)`、`navigator`、`location`/`history`、`createElementNS`、`document.body/head/readyState`、`ownerDocument`、`firstElementChild` 家族、`contains`/`isSameNode`/`getRootNode`、`HTMLInputElement` 等构造器；`wrap_element` 改为全节点缓存（修 Element Plus 列注册 identity 失败）。回归十页全 SAME、四组自检通过、`webcomponents_api` 34/0；体积 10,419,726 → **10,429,966** 字节（66.3%）。准入契约见 `ROADMAP.md`「兼容性准入契约」

- 阶段13 第一片（localStorage）：`build\stage13a_js.log`（**92 OK / 0 FAIL**）、`build\stage13a_dirty_*.log`（八页 477/477/474/474/474/474/474/474，全 0 不一致）、`build\stage13a_ui.log`（33 OK）、`build\stage13a_tray.log`（OK）、`build\stage13a_storage.png`（**67,498**，`2F49D89E…C25B6AAB`，第二遍打开 `persist = "yes"`）、`build\stage13a_win_1.png`（起窗即读到上次写的 `persist = "yes"`）→ `stage13a_win_2.png`（退出后重启仍在）、`build\stage13a_window.log`、六张老基线复跑逐字节未变（`chk13a_events.png` / `chk13a_js_gap.png` / `chk13a_scroll_top.png` / `chk13a_geometry.png` / `chk13a_keyboard.png` / `chk13a_focus.png`）

---

## 文档索引

- 想改代码前先读：`RULES.md`
- 想知道为什么这么选：`ARCHITECTURE.md`
- 想知道下一步做什么、验收标准是什么：`ROADMAP.md`

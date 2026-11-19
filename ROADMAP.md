# webglance 路线图

目标：让 webglance 在“现代主流网页 / 管理后台”范围内替代 WebView，而不是追求 Chromium 全量兼容。

排序原则：先补“替代 WebView 的产品能力”，再补“页面兼容性”；先做能验收的闭环，再扩 API 数量。

## 阶段 0：独立起点（本阶段）

- 从 mini-ele `754895b` 复制可构建源码树；
- 独立仓库、品牌、可执行文件、打包脚本、数据目录；
- 首次构建；
- 三套自检；
- 新 README / 兼容性分级 / 架构 / 路线图。

验收：`build\webglance.exe --version` 输出 `webglance 0.1.0`；三套自检全过；离屏页面截图正常。

## 阶段 1：可被宿主嵌入（最高优先）

为什么先做：现在只能当独立 exe 用，不能真正替 WebView。

已落地（最小闭环）：

- 引擎抽成 object library，`webglance.exe` 与 `webglance.dll` 共用；
- 稳定 C ABI（不透明句柄、C 结构、回调），头文件 `include/webglance.h`；
- 子 HWND 嵌入模式，内部 DIB + `BitBlt`，16ms 定时器驱动 `page_tick`；
- `load_html` / `load_file` / `navigate` / `navigate_async` / `resize` / `eval` / `title` / `last_error` / `repaint`；
- `navigate` 已接 HTTP/HTTPS、302 最终 URL、响应头/`<meta>` charset、gzip、相对资源基准；
- `navigate_async` 后台线程抓取，结果回 UI 线程建页；`is_loading` 查询在途状态，`cancel_navigation` 做协作式取消；
- 加载、标题、console、导航意图、新标签、错误事件回调；
- 示例宿主 `samples/embed_host`，带 `--selftest`、`--selftest-url`、`--selftest-url-async`、`--selftest-url-cancel`、`--selftest-url-progress`、`--selftest-input`、`--selftest-cookie`、`--selftest-cookie-read` 与 `--capture`；
- 自检：正文 775 字符、`1+1=2`、异常返回 -1、缩放 800x600、内存 HTML 标题/正文；
- HTTP fixture 自检：同步/异步 200、302、GBK 响应头、GBK meta、gzip、相对 fetch、`/slow` 取消、`/big` 进度；
- `LOAD_PROGRESS` 事件：`code` 为百分比（总长度未知时 -1），`text` 为 `received/total`；
- 宿主输入/焦点自检：真实鼠标消息点选输入框、`WM_CHAR` 输入、按钮内联 `onclick` 执行；
- `tools/make_msvc_lib.ps1` 用项目内 `gendef` + `llvm-dlltool` 生成 `webglance.lib`（COFF x86-64 导入库）；
- 抓图 `docs/evidence/embed-host.png` 证明 DLL 子窗口真的绘制了页面。

仍未完成：

- 异步进度在连接/发送/接收阻塞时无法推进；同步导航不发进度事件；取消在阻塞时需要等超时；
- 没有多实例/压力测试，没有进程隔离；
- MSVC `.lib` 已生成，但本机没有 MSVC `cl.exe`/`link.exe`，真实 MSVC 链接验收未做。

验收：一个最小 Win32 宿主把 webglance 嵌进自己的窗口，加载本地 `index.html`，收到标题/加载/控制台事件，并能执行一段 JS 改页面文本。

## 阶段 2：登录态与网络基线

为什么先做：后台页面跑不跑得起来，第一道坎是登录和接口。

已落地：

- 网络层与 `document.cookie` 共用一份进程级 cookie jar；
- 支持 host-only / `Domain` / `Path` / `Expires` / `Max-Age` / `Secure` / `HttpOnly`；
- 302 改为手动逐跳：每跳写 `Set-Cookie`，下一跳按 jar 带 `Cookie`，303 与 301/302 的 POST 降成 GET，307/308 保留方法和体；
- 落盘 `%LOCALAPPDATA%\webglance\cookies.dat`，重启进程仍保持；脚本不能覆盖/删除同 key 的 HttpOnly cookie；
- 本地夹具 `/cookie-page` 覆盖 JS 写入、HttpOnly 隐藏但网络发送、302 跳转 cookie、同 key 覆盖、删除和跨进程读回。

仍未完成：

- SameSite 策略、Public Suffix List、分区 cookie 未做；
- 多进程同时写 `cookies.dat` 是最后写入者胜，没有文件锁/合并；
- ~~CORS 预检、br/deflate、HTTP 缓存~~（已完成：跨域 OPTIONS + ACAO/ACAM/ACAH、gzip/deflate/br、ETag/Last-Modified/304 进程内 LRU）；凭证模式、SRI、HTTP/2 显式协商未接。

验收：本地登录页写 cookie，后续 fetch 自动带；重启进程后仍保持；跨域预检通过；gzip/br 页面都能读。cookie、CORS、br/deflate、缓存均已通过。

## 阶段 3：主流前端高频缺口

- ~~外部 `@font-face` 加载~~（已完成：内联/外部、ttf/otf/woff1/woff2、相对路径与 HTTP、按 URL 缓存）；
- `position: sticky`；
- `box-shadow` / `filter` / 基础 transition/animation；
- ~~iframe 渲染与嵌入~~（已完成：阶段 49/50，同源/跨域 `src`、`srcdoc`、sandbox、动态增删、子帧滚动条、事件转发、`postMessage`）；
- ~~WebSocket 客户端~~（已完成：ws/wss、文本/二进制/close、独立接收线程）；
- 常用 DOM/几何 API 补齐（`createElementNS`、NodeList、getBoundingClientRect 边角）。

验收：三套语料逐字节回归一致；新增本地夹具覆盖每项；至少两个使用外部字体的真实页面可读。

## 阶段 4：窗口与消息桥

- `window.open` 的 WindowProxy/opener 语义；
- `postMessage` / `message` 事件；
- 命名窗口、父子关闭联动；
- 宿主原生桥（`window.webglance`）白名单能力。

验收：父页面打开子页，子页 `opener.postMessage` 回到父页；关闭子页后父页收到事件；不依赖独立进程的隐式行为。

## 阶段 5：真实页面验收集

- 固定 5–10 个现代站点/后台页面；
- 每页记录首屏、主交互、控制台、请求、与 Chromium 差异；
- 区分“功能失败”和“可接受排版偏差”；
- 把失败项收敛成阶段 3/4 的具体工作项。

验收：A 层页面全部通过；B 层缺口有明确清单，不再用“应该能跑”描述。

## 阶段 6：发布与诊断

- 崩溃报告、日志、符号化路径适配新品牌；
- 打包、安装、卸载、许可证；
- 版本与发布说明；
- 性能基线（启动、首屏、常驻内存、包体）。

验收：便携包和安装包都能在干净目录运行；崩溃报告能定位到 `webglance.map`；包体不超过 20 MB。

## 阶段 7：网络与安全收口（阶段 47）

- WebSocket 传输层从 WinHTTP 换到 IXWebSocket + mbedTLS + zlib，启用 `permessage-deflate` 与子协议；
- `Content-Encoding: deflate` 解压换 libdeflate；
- cookie 的 `Domain` 边界换 libpsl（内置 DAFSA，不依赖外部数据文件），补 `SameSite=Lax|Strict|None`；
- SRI 覆盖外链 `<script>` 与 `<link rel=stylesheet>`：Windows 走 BCrypt，非 Windows 走 BearSSL 哈希；
- SameSite 上下文接到顶层导航、fetch/XHR、外链脚本与样式表。

验收：`ws-hello-ws`、`ws-hello-deflate`、SRI 正确/错误摘要、PSL/SameSite 探针、HTTP codec/gzip/cache/cors/redirect/GBK 回归；Windows 与 Android 侧都只依赖可移植 C/C++（平台壳除外）。

## 阶段 8：字符集解码统一（阶段 48）

- 新增 `src/text_encoding.{h,cpp}`：任意声明字符集 → UTF-8，Windows/Android 共用 libiconv；
- `main.c` 与 `host_api.cpp` 删除 `MultiByteToWideChar` 代码页分支，改为同一适配层；
- 支持 GBK/GB18030、Big5/Big5-HKSCS、Shift_JIS/CP932、EUC-KR/CP949、windows-1252、UTF-16LE/BE；
- 非法字节替换 U+FFFD，未知编码回退到 `<meta charset>`，再回退原始字节；
- libiconv 只编 `iconv.c` + 编码表，LGPL-2.1，源码随仓库分发。

验收：GBK/GBK-meta/Shift_JIS/Shift_JIS-meta/Big5/GB18030/windows-1252/UTF-16LE/未知头回退/非法字节 全部解码正确；gzip、WOFF1、WebSocket、cookie、CORS 回归不退化。

## 阶段 9：iframe 嵌套浏览上下文（阶段 49）

- `el_iframe` 替换元素 + 父页 `frames` 树：每个子帧独立 `Document`、QuickJS realm、base URL、origin、事件循环与渲染缓冲；
- `src` / `srcdoc` 子帧加载：HTTP(S) 走同一网络层与 cookie 上下文，`file:///` 走本地文件，失败页兜底；
- 父页按 iframe 矩形裁剪合成，完全可见时零拷贝直画；子帧尺寸变化自动 `page_set_viewport`；
- 鼠标、滚轮、键盘、文本输入、焦点按坐标转发到子帧，父子焦点切换回退；
- JS 桥：`contentWindow` / `contentDocument` 轻量代理，同源读写走 `js_eval_global_capture` 到子引擎，跨域只暴露 `postMessage`；
- 页面层双向消息队列，`page_tick` 每帧排空 inbox 并递归子帧；`MessageEvent.source` 指向父/子代理；
- 多引擎事件派发收口：新增 `engine_for_ctx`，事件派发期间 `g_engine` 切到当前上下文，避免子帧 `dispatchEvent` 落到父引擎导致 SIGSEGV。

验收：无 JS iframe 抓图、`--selftest-frame` 点击转发、HTML `postMessage` ping/pong 抓图、HTTP `/frame-page`、`/frame-srcdoc`、`/frame-post-page` 全部通过；`--selftest-input` / `--selftest-js` 不退化。

## 阶段 10：iframe 边界收口（阶段 50）

- `sandbox` 属性：解析 `allow-scripts` / `allow-same-origin` / `allow-forms` / `allow-top-navigation(-by-user-activation)` / `allow-popups(-to-escape-sandbox)` / `allow-modals` / `allow-pointer-lock`；无 `allow-scripts` 的子帧不建 JS 引擎；无 `allow-same-origin` 的子帧按 opaque origin 处理，`contentDocument` 恒为 `null`，`contentWindow.eval` 也不可用；
- 动态 iframe：`rebuild_if_dirty` 后 `sync_iframes` 扫描 DOM，新增/移除节点建/销毁子 page，改 `src`/`srcdoc`/`sandbox` 只换子 page、保留 `frame-id` 与代理身份；`load_iframes` 保留为兼容包装；
- 子帧独立滚动条：12px overlay，按 `doc->height() - viewport` 判断是否需要，支持轨道点击跳转和拖动；父页在 `frame_at` 之前先命中滚动条；
- `window.open`：统一返回 WindowProxy（`closed` / `close()` / `focus()` / `blur()` / `postMessage()` / `location` / `opener`），sandbox 无 `allow-popups` 时返回 `null`；
- 修复跨引擎求值：`js_eval_global_capture` 保存/恢复 `g_engine`，避免一次 `contentWindow.eval` 把全局指针留在子引擎、父页销毁时 SIGSEGV；
- 修正 iframe 几何取证：`eval_rect` 返回的是中心点，新增原始 `left/top/width/height` 断言，确认 20,20/400×300 无需改宿主。

验收：`--selftest-frame` 输出 `frame-geom=ok raw=20 20 400 300`；`--selftest-frame-dynamic` 输出 `dynamic-create=one`、`dynamic-srcdoc=two`、`dynamic-remove=0|0`、`sandbox-opaque=null`、`sandbox-same-origin=same`、`sandbox-no-scripts=`、`sandbox-allow-scripts=ran`、`window-open-proxy=[object Object]|false`、`sandbox-no-popups=null`、`frame-scroll-y=1000`；HTTP `/frame-page` 抓图不退化。

边界：`allow-forms` / `allow-top-navigation` / `allow-modals` 只解析位，表单提交、top 导航和原生弹窗本身尚未实现；`window.open` 的真实窗口仍是独立进程，跨进程拿不到 `closed` 信号，`opener`/跨窗口 `postMessage` 未接。

## 阶段 11：共用 JIT 后端（阶段 51）

- vendor SLJIT（BSD-2-Clause，commit `23d64b71`）；`sljit` / `sljit_regex` 两个静态库目标；
- 正则 JIT：不改 `deps/quickjs/libregexp.c`，只在该 TU 把 `lre_compile` / `lre_exec` 重命名为 `*_interp`，由 `src/jit/jit_regex.cpp` 提供公共符号包装；`bc_buf` → pattern/flags/指纹表，命中安全子集走 `regexJIT`，其余回退解释器；
- 正则安全子集：`capture_count==1`、8-bit、全 ASCII、无 `(?`/`\d`/`\w`/`\s`/`\b`/`\x`/`\u`/backreference/lazy quantifier；非 DOTALL 的 `.`、`^` 非开头、`$` 非末尾、`$` 遇末尾换行全部回退；
- 选择器 JIT：`src/js_dom.cpp` 的 `css_find` / `css_matches` 先试 `src/jit/jit_selector.cpp`；只编译 `tag` / `#id` / `.class` / `*` 的单个 compound，组合子/属性/伪类/转义回退 Lexbor；代码按 selector 文本缓存 512 条；
- 统一开关 `WEBGLANCE_JIT=0`，统一统计 `regex=compile/hit/fallback selector=...`；
- JS baseline 暂不接：`JS_CallInternal` 是 `quickjs.c` 的 static，公共 API 没有调用钩子，改它违反 R1；换 V8/Hermes 会吃掉包体预算。

验收：`--selftest-js` 新增正则/选择器断言，输出 `regex=8/7/32 selector=3/5/0 js=0/0/0`；`WEBGLANCE_JIT=0` 输出 `regex=0/0/40 selector=0/0/0`，同一套断言全部通过；`--selftest-frame` / `--selftest-frame-dynamic` / `--selftest-input` / HTTP `/frame-page` 不退化。

边界：正则 JIT 只覆盖安全子集，不处理捕获组、Unicode、ignorecase、multiline；选择器 JIT 只加速 DOM API，不改 litehtml 样式匹配；没有 profiler 数据，收益需在真实页面测量；代码缓存是整表清空，不是 LRU。

## 阶段 12：QuickJS JS JIT（阶段 52–53）

- 放宽 R1（R1.1 例外）：只改 `deps/quickjs/quickjs.c`，在 `JS_CallInternal` 帧初始化后加一个 `wg_js_jit_try_run` 钩子；diff 落在 `patch/quickjs-js-jit-hook.patch`，可反向回退；
- 桥接 ABI `src/jit/jit_js.h` 只暴露指针/长度/计数，不把 `JSFunctionBytecode` 私有布局带进 `src/jit`；
- 阶段 52：JS baseline 模板，线性翻译 QuickJS bytecode，通用路径调 C helper；数值/局部变量/参数/跳转/`add_loc`/`inc_loc`/比较做机器码内联；
- 阶段 53：换成**非装箱数值 tier**。表达式栈/局部/参数都是 raw double；前 3 个局部常驻 `SLJIT_FR0..FR2`；比较+分支融合；`add_loc`/`inc_loc`/`dec_loc` 直接浮点运算；入口一次性 number guard；常量折叠；旧模板仅在 `WEBGLANCE_JIT_JS_TEMPLATE=1` 时启用；
- 安全子集：数值、局部变量、参数、常量、循环；对象/属性/数组/闭包/调用/异常/`var_ref`/generator/async 整函数留在解释器；
- 缓存 64 个函数，前 2 次解释，第 3 次编译；bytecode 字节副本 + `memcmp` 防地址复用误命中；运行时回退 2 次标记失败；
- 燃料 2,000,000 次跳转，按 1024 次回边一批扣减；失败/异常统一恢复 arg/var 快照；
- 开关：JS JIT 默认开启，`WEBGLANCE_JIT_JS=0` 关闭；`WEBGLANCE_JIT=0` 关闭全部 JIT；`--selftest-js` 自动开启 JS JIT。

验收：`--selftest-js` 输出 `regex=8/7/32 selector=4/10/0 js=4/174/42`，全部通过；`WEBGLANCE_JIT=0` 输出 `regex=0/0/40 selector=0/0/0 js=0/0/0`，全部通过；`_num1/_num1b/_num1s/_num_edge/_num_stress/_num_fold` 全通过；iframe/input/HTTP `/frame-page`、`/frame-post-page`、`/frame-srcdoc` 不退化。

边界：6M 次纯数值循环已从解释器 122–128 ms 降到 16–20 ms（约 6–7x）；页面级基准 `benchmarks/jit_page_load.html` 5 次中位数为 138 ms → 48 ms（约 2.9x），JS 计算 126 ms → 38 ms（约 3.3x），校验值一致。loop-header OSR 未实现，对象/属性/调用 inline cache 未实现；这两项需要第二钩子/对象 IR，不在当前单点钩子范围内。WAMR Fast JIT 因上游不支持 Windows 且与 GC/SIMD 冲突，未接入；WAMR 保持 Fast Interp。正则/选择器 JIT 默认开启，不做 JS 的通用 deopt/GC safepoint 框架。

## 阶段 13：正则 ASCII 子集扩展（阶段 54）

- `src/jit/jit_regex.cpp` 从“只认字面量/字符类”扩到：
  - `\d` → `[0-9]`、`\w` → `[A-Za-z0-9_]`、`\s` → `[ \t\r\n\f\v]`；字符类内展开为对应 class fragment；
  - ASCII `i`：类外字母/类内字母/范围都按 ASCII 大小写展开；
  - `\n` / `\r` / `\t` / `\f` / `\v` 改写为真实控制字符；
  - 字面量前缀预过滤：非锚定用 `memchr` + `memcmp`，锚定/sticky 只做一次 `memcmp`，找不到直接返回 0；
- 仍回退：捕获组、Unicode、multiline、named groups、`\b`/`\B`、`\x`/`\u`/`\p`、backreference、数字转义、`\D`/`\W`/`\S`、lazy quantifier、非 DOTALL 的 `.`；
- `\s` 遇到 8-bit NBSP（0xA0）回退解释器，保持 JS 空白语义；不改 vendored `regexJIT.c`。

验收：`--selftest-js` 新增 `re11`–`re27`，输出 `regex=27/25/2 selector=4/10/0 js=4/174/39`，全部通过；`WEBGLANCE_JIT=0` 输出 `regex=0/0/57 selector=0/0/0 js=0/0/0`，同一套断言全部通过；`webglance_embed_host.exe --selftest-frame` / `--selftest-frame-dynamic` / `--selftest-input` 全通过；`benchmarks/jit_regex_advanced_page.html` 5 次中位数：scan 375 → 7 ms（53.6x）、class 686 → 61 ms（11.3x）、i 184 → 11 ms（16.7x），合计 1245 → 79 ms（15.8x），`n=0 m=0 k=40 len=444000` 一致。

## 阶段 14：CSS 选择器全量扩展（阶段 55）

- `src/jit/jit_selector.cpp` 从“单 compound”重写为完整选择器引擎：
  - 组合子：后代空格、`>`、`+`、`~`；顶层逗号选择器列表；
  - compound：`tag` / `*` / `#id` / `.class` / 多 class；
  - 属性：`[attr]`、`=`、`~=`、`|=`、`^=`、`$=`、`*=`，引号/裸值、`i` / `s` flag；
  - 伪类：`:first-child`、`:last-child`、`:first-of-type`、`:last-of-type`、`:only-child`、`:only-of-type`、`:empty`、`:root`、`:not()`、`:is()`、`:where()`，逻辑伪类参数可为完整列表并嵌套（深度上限 8）。
- 匹配改成右到左回溯：`>` 查 parent，后代查所有祖先，`+` 查最近前一个元素兄弟，`~` 遍历更早兄弟；递归深度上限 64。
- 祖先 BloomFilter：128 bit，FNV-1a 哈希 tag/id/class token，后代回溯前先做“肯定不存在”快速否定。
- compound 谓词：SLJIT 内联 `node->type`，tag/id/class 合并为一次 `wg_jit_sel_core(node, core_desc*)`；属性/伪类留在 C 侧。
- document 级索引：id/tag/class → node*，懒构建；单链且最右 compound 有 id/tag/class 时先用候选集；DOM 代际失效。
- 结果缓存：`querySelectorAll` 按 selector + root 缓存，仅 `stop_after==0`、结果 ≤ 8192 节点，上限 128 条。
- Lexbor 回退解析缓存：`js_engine` 按 selector 文本缓存 `lxb_css_selector_list_t*`，上限 64 条，引擎销毁时统一释放。
- 开关：`WEBGLANCE_JIT_SELECTOR=0` 单独关闭选择器 JIT；默认开启。

验收：`--selftest-js` 新增 `sel12`–`sel29`，输出 `regex=27/25/2 selector=24/94/0 js=4/174/39`，全部通过；`WEBGLANCE_JIT=0` 同一套断言全部通过；`--selftest-ui`、`--selftest-tabs`、`--selftest-frame`、`--selftest-frame-dynamic`、`--selftest-input` 全部退出码 0。基准 `benchmarks/jit_selector_chain_page.html` 5 次中位数 91 → 24 ms（3.79x）；`jit_regex_selector_page.html` 选择器 44 → 26 ms（1.69x），正则 3423 → 2359 ms（1.45x）。

边界：仍回退 Lexbor 的语法包括 `:nth-child()` / `:nth-of-type()`、状态类伪类、伪元素、CSS 转义和命名空间；选择器 JIT 只加速 DOM API，不改 litehtml 的样式解析与布局匹配。

## 阶段 15：三大 JIT 前端增量强化（阶段 56）

- 选择器 JIT：
  - 索引从整表失效改为**增量变更**：`wg_jit_selector_note_mutation(kind,target,added,removed,attr_name,old_value,old_len)`，属性变更只更新目标节点的 id/tag/class/属性桶，子树增删走 `index_add_subtree` / `index_remove_subtree`；
  - 新增属性索引 `attrs` 与 `attr_values`（`名\x1f值`），覆盖 `[attr]` 和大小写敏感的 `[attr="value"]` 查询规划；
  - 查询规划只取链的**最右复合选择器**候选桶；修掉空候选合并的 `size() < size()` 误判，首个非空桶直接落位；
  - 新增 `:nth-child()` / `:nth-of-type()`：`odd` / `even` / `n` / `-n` / `2n+1` / `3` / `+3`；
  - 纯 `#id` 查询走 id 桶快路径；多链合并和 mutation 后用 `document_order_compare` / `sort_document_order` 恢复文档顺序。
- 正则 JIT：
  - 顶层 `|` 多分支各取 ≥2 字节字面量前缀，形成 `prefix_alts`；否则用 256 位首字节掩码 `first_mask[4]`；
  - 前缀长度 ≥4 用 BMH 跳表（`find_prefix_bmh`），多前缀用并集首字节 + `memcmp`（`find_any_prefix`），掩码用 `find_mask` 线性筛起点；
  - `\d` / `\w` / `\s` 和 ASCII `i` 的改写保持不变，所有新过滤都可回退。
- JS 数值 tier：
  - 新增 `mod/pow`（`fmod`/`pow`）与 `and/or/xor/shl/sar/shr`（ECMAScript ToInt32，移位 `&31`），走 `wg_jsjit_numeric_binary`；
  - 新增 `not/lnot`（`wg_jsjit_numeric_unary`）、`nip1`；
  - `===` / `!==` / `==` / `!=` 只在紧跟 `if_true/if_false` 时融合成浮点比较跳转，不压 bool 结果；其他形态回退解释器；
  - 修掉 `numeric_validate` 中 `OP_not/OP_lnot` 与等式校验共用 `case` 块导致的“所有函数被拒”分组错误；
  - 删除未使用的等式 helper/emitter 和临时调试打印。

验收：`--selftest-js` 输出 `regex=27/25/2 selector=23/96/0 js=6/350/37`，`re1..re27`、`sel1..sel29`、`js1..js7` 全部 `ok`，结果“全部通过”；`WEBGLANCE_JIT=0` 同一套断言全部通过。`--selftest-ui`、`--selftest-tabs`、`--selftest-frame`、`--selftest-frame-dynamic`、`--selftest-input` 全部退出码 0。基准 5 次中位数：选择器链 90 → 20 ms（4.5x）；正则/选择器同页正则 3355 → 2500 ms（1.34x）、选择器 45 → 42 ms（1.07x）；页面加载 137 → 52 ms（2.63x）、JS 计算 124 → 38 ms（3.26x）；正则高级 scan 379 → 13 ms（29.2x）、class 723 → 65 ms（11.1x）、i 199 → 11 ms（18.1x），合计 1301 → 89 ms（14.6x）。

边界：loop-header OSR、对象/数组属性 IC、调用 IC、字符串/内建快路径仍未实现，需要第二钩子与对象 IR；WAMR 保持 Fast Interp，未追 JIT。选择器仍回退状态类伪类、伪元素、CSS 转义和命名空间；等式比较的非分支形态仍回退解释器。

## 阶段 16：轻量 Web API 后端（阶段 57）

- 依赖：SQLite amalgamation 3.54.1（公共领域）与 miniaudio（公共领域 / MIT-0），只在 `deps/` 下 vendor，不改第三方源码；
- IndexedDB：`src/web_api.cpp`，SQLite 路径 `%LOCALAPPDATA%\webglance\idb\<fnv1a64(origin+name)>.db`，按 origin 隔离；表 `meta` / `stores` / `records`，支持 `open` / `createObjectStore` / `put` / `add` / `get` / `getAll` / `getAllKeys` / `delete` / `clear` / `count`、`keyPath` / `autoIncrement`、事务 `oncomplete`；值按 JSON 文本存，无 Blob/Date/嵌套 keyPath/回滚/索引查询；
- WebAudio：`src/audio_miniaudio.c` + `src/web_api.cpp` JS shim，`AudioContext` / `OscillatorNode` / `GainNode` / `AudioParam` 常用路径，miniaudio 8 个振荡器槽；无 `decodeAudioData` / `AudioWorklet` / 完整节点图；
- Worker：每个 Worker 独立 `JSRuntime` + `JSContext` + `std::thread`，`data:` / 内联脚本、`postMessage` / `onmessage` / `terminate`；无模块、`importScripts`、嵌套 Worker；
- 接线：`src/js_dom.cpp` 在 `js_engine_create` 调 `web_api_install`、`js_tick` 调 `web_api_tick`、`js_engine_destroy` 调 `web_api_destroy`；失败只打日志，不阻断 DOM/JS；
- `CMakeLists.txt` 增加 `sqlite3` / `miniaudio` 静态库，并链接进 `webglance_engine` / `webglance` / `webglance_embed`。

验收：`--selftest-js` 输出 `regex=27/25/2 selector=23/96/0 js=6/350/43`，全部通过；`tests/web_api_smoke.html` 离屏跑出 `PASS ... idb-stores/put/get/count/tx/auto-key/auto-all/delete、worker、audio-start/stop`，退出码 0；`--selftest-ui` / `--selftest-tabs` / `--selftest-frame` / `--selftest-frame-dynamic` / `--selftest-input` 全部退出码 0。

边界：WebGL / WebGPU / WebRTC / Service Worker / 视频音频解码本轮不做；IndexedDB 不做真正回滚与 Blob/Date；WebAudio 不接解码与 `AudioWorklet`；Worker 不接模块脚本与 `importScripts`。

## 阶段 17：IndexedDB 游标与索引（阶段 58）

- 表结构增加 `indexes(store,name,key_path,uniqueness)`，旧库用 `CREATE TABLE IF NOT EXISTS` 自动补表；`deleteObjectStore` 同时清 `records` / `indexes` / `stores`。
- JS 层新增 `IDBKeyRange`（`only` / `lowerBound` / `upperBound` / `bound` / `includes`），键比较按 number < string < Date < 其他，数字按大小、字符串按字典序；`getAll` / `getAllKeys` / `count` 改为标准语义：首参数是 key 或 range，第二参数才是 count。
- 游标：`openCursor` / `openKeyCursor`，方向 `next` / `prev` / `nextunique` / `prevunique`，方法 `continue(key)` / `advance(n)` / `update` / `delete`；store 侧按 JS 键比较重新排序，修正 SQL `sort` 对负数顺序的反向问题。
- 索引：`createIndex(name,keyPath,{unique})` / `index(name)` / `indexNames`，索引查询通过扫描 store 记录并按 `keyPath` 取值，支持 `get` / `getAll` / `getAllKeys` / `count` / `openCursor`。
- 冒烟页扩充：`idb-keyrange-class` / `idb-keyrange-only` / `idb-range-getall` / `idb-range-keys` / `idb-range-count` / `idb-cursor` / `idb-index-meta` / `idb-index-getall` / `idb-index-keys` / `idb-index-count` / `idb-index-unique-cursor`，离屏结果 `PASS` 且退出码 0。

边界：索引不是 SQL 真索引，`unique` 只展示不强制，`multiEntry` 恒 false；`openCursor` 每次把 store 记录拉进内存再过滤；游标 `update/delete` 走 store 的 put/delete，事务只在首次请求结束时触发 `oncomplete`，继续 `continue` 不延长事务。

## 阶段 18：Worker 外部脚本与模块（阶段 59）

- `Worker(url, {type})` 先按页面 URL 解析成绝对地址，再由 C 侧读取 `file:` / `http(s):` / `data:` 脚本；相对地址与 `..` 段做路径归一化，`file:` 保留盘符。
- `importScripts(...)`：在 Worker 线程里按 Worker 脚本 URL 同步解析并 `JS_Eval` 每个脚本，异常直接抛回调用方；`self.importScripts` 与全局同名。
- 模块 Worker：`{type:'module'}` 走 `JS_Eval` 的 `JS_EVAL_TYPE_MODULE`，并给 Worker JSRuntime 装 `JS_SetModuleLoaderFunc`；静态 `import` 由 loader 读文件/HTTP、编译成 `JSModuleDef` 并按绝对名缓存。
- 事件：注入轻量 `addEventListener`/`removeEventListener`/`__miniWorkerDispatch`，C 侧在 `onmessage` 之后派发监听器；`event` 带 `data` 与 `type:'message'`，`this` 指向 `self`。另补 `self.close()` / 全局 `close()` 置停止位。
- 冒烟页新增 `worker-importscripts`（外部脚本 + `importScripts` + `addEventListener`）与 `worker-module`（模块静态 import），离屏结果 `PASS` 且退出码 0；`--selftest-js` 仍全通过。

边界：仍未支持嵌套 Worker、SharedWorker、`postMessage` 的 transferable/结构化克隆（只走 JSON）；`importScripts` 与模块 loader 是同步读取，HTTP 会阻塞 Worker 线程。

## 阶段 19：Worker 收口（阶段 60）

- `blob:` Worker：`URL.createObjectURL(blob)` 在 C 侧登记文本内容，`Worker` 读取时按 URL 取回；`revokeObjectURL` 删除登记。
- 动态 `import()`：给 Worker runtime 装 `JS_SetDynamicImportFunc`，走 `JS_LoadModule` + `JS_FinishDynamicImport`；Worker 消息循环与启动阶段增加 `JS_ExecutePendingJob` 泵，异步 import 的 promise 能落地。
- 主线程 `Worker` 增加 `addEventListener`/`removeEventListener`、`onerror`/`onmessageerror`；worker 内 `addEventListener('error')` 也能收到脚本异常。
- 冒烟新增 `worker-blob`、`worker-dynamic-import`、`worker-error-event`、`worker-close`/`worker-close-after`；HTTP Worker 与 HTTP 模块用 `tests/worker_http.html` + `tests/worker_http_server.py` 单独验证。

边界：仍不做 Blob 二进制分片、nested Worker、SharedWorker、transferable；`blob:` 只适合文本脚本。

## 阶段 20：IndexedDB 约束与事务收口（阶段 60）

- `createIndex(..., {unique:true})` 创建前扫描现有记录，冲突直接抛 `ConstraintError`；`put`/`add` 写入前按唯一索引校验，更新同一主键不误判。
- `deleteIndex(name)` 落地并同步 `indexNames`；索引 keyPath 支持点号路径。
- 显式 `Date` 键使用 `d:<ms>` 编码，`getAll(IDBKeyRange.only(date))` 可命中；`indexedDB.cmp` 改用与游标一致的键比较。
- `transaction.abort()` 置中止位，后续排队请求以 `AbortError` 失败，不再写库；`onabort` 触发，`oncomplete` 不再触发。

边界：仍没有 SQLite 事务级回滚，已写记录不会撤回；索引仍是扫描模拟，不是 SQL 真索引；`multiEntry` 恒 false。

## 阶段 21：弹窗 WindowProxy 收口（阶段 60）

- `window.open` 改用 `mini_ele_spawn_window_tracked`，保留子进程句柄；WindowProxy 的 `closed` 改为查进程状态，`close()` 真正结束子进程，`focus()` 按 PID 找窗口并置前。
- `about:blank` 仍只返回内存代理，不额外拉进程。

边界：跨进程 `opener`、父子 `postMessage` 仍未接；`position: sticky` 与 sandbox 的 `allow-forms`/`allow-top-navigation`/`allow-modals` 行为仍缺原生表单/弹窗/跨文档导航支撑。

## 阶段 22：position:sticky 顶部子集（阶段 61）

- litehtml 的 CSS 值表增加 `sticky`，布局仍把它留在文档流，`is_positioned()` 为真，绘制走 positioned 分支。
- `render_item` 增加 `sticky_dy`；每次 `page_render` 前宿主遍历渲染树，用 `文档 y - scroll_y` 和 `top` 计算吸顶偏移，`draw_positioned` 把整棵子树统一平移。
- 新增 `tests/sticky_header.html`：56px header + 20 行内容，`scrollTo(0,520)` 后 header 仍停在视口顶端，列表继续滚动；截图 `build/_sticky.png` 验收。

边界：只支持顶部吸顶（`top:0` / `top:Npx`），不支持 `bottom`、左右吸顶、嵌套滚动容器、吸顶元素在容器底部停止；`getBoundingClientRect` 仍返回文档坐标，SVG/Canvas 等独立叠加层暂不跟随。

## 阶段 23：WebGL 1 子集（阶段 62）

- `canvas.getContext("webgl")` / `"experimental-webgl"` 返回可用上下文，与 `"2d"` 互斥；`drawingBufferWidth/Height`、`canvas` 回指、上下文销毁与 canvas 生命周期绑定。
- 后端：vendor PortableGL 0.101.0 单头文件（MIT，C99 软件光栅化），`src/webgl_host.{h,cpp}` 封装初始化、RGBA8 左上原点、像素读回（`glReadPixels` 后上下翻转）与资源表；`canvas_host` 增加 `webgl_ctx* gl`、`canvas_attach_webgl`，合成路径在 WebGL canvas 上取 WebGL 像素而不是 canvas_ity。
- 绑定：约 60 个方法（shader/program/buffer/attribute/uniform/draw/state/texture/readPixels/getParameter/getString/getExtension/getPrecision/getContextAttributes/isContextLost）与约 100 个常量；`define_webgl_class` 在引擎创建时安装，引擎销毁时释放所有 WebGL 上下文对象。
- 常量映射：PortableGL 的 `GLenum` 是自定义顺序枚举，不是 Khronos 数值；宿主层统一把 WebGL 的 target/usage/type/format/clear mask/draw mode/cap/depth/blend/cull/frontface/texture pname/value/active unit/pixel store 翻译成 PortableGL 枚举，`getError` 再翻译回 WebGL 错误码。
- GLSL shim：不解析通用 GLSL，只识别常见教学/演示形状——`attribute vec3/vec4 position`、`attribute vec4 color`、`attribute vec2 texcoord`、1–2 个 `uniform mat4`、`varying vec4 color` / `varying vec2 texcoord`，fragment 写常量色、varying 或 `texture2D`；无法识别时 link 失败并写 info log。
- 验收：`tests/webgl_triangle.html` 在 320×240 canvas 上建 shader/program、两个 buffer、矩阵 uniform、`clear` + `drawArrays(TRIANGLES)`，`readPixels` 中心 `128,63,63,255`、角落清屏色 `25,51,76,255`、`error=0`，页面输出 `PASS`；截图 `build/_webgl.png` 显示红绿蓝插值三角形。
- 回归：`--selftest-ui` / `--selftest-tabs` / `--selftest-js` / `--selftest-frame` / `--selftest-frame-dynamic` / `--selftest-input` 六条 lane 退出码全 0；Web API 冒烟 `tests/web_api_smoke.html` 仍 `PASS`。
- 阶段 62 补齐（简单实现）：`texImage2D` 支持 6 参数 canvas 纹理源，`texSubImage2D` 支持 7 参数 canvas 与 9 参数字节；`pixelStorei` 记录 `UNPACK_FLIP_Y_WEBGL` / `UNPACK_PREMULTIPLY_ALPHA_WEBGL` 并应用到上传行序/alpha；shader shim 识别 `vColor * texture2D(...)` 颜色×纹理固定模板；`getParameter` 返回 viewport/scissor/clear 值/颜色掩码/depth range 等数组与常用绑定值，补 `getShaderSource` / `getAttachedShaders` / `getActiveAttrib` / `getActiveUniform` / `blendEquation(Separate)` / `clearDepth` / `depthRange`。关键修复：绑定纹理时分别保存 PortableGL 纹理 id 与 JS 对象 key，避免采样用错 id 导致全黑。验收 `tests/webgl_texture.html` 输出 `PASS tl=255,0,0,255 tr=0,255,0,255 bl=0,0,255,255 br=255,255,0,255 bl2=0,0,0,255 viewport=0,0,320,240 attached=2 attr=aPos uni=uMVP error=0`，截图 `build/_webgl_texture.png` 显示四色块与黑块。
- 阶段 64 补齐（简单实现）：FBO/render-to-texture 接入 PortableGL 的 `glGenFramebuffers` / `glBindFramebuffer` / `glFramebufferTexture2D` / `glCheckFramebufferStatus`，JS 侧提供 `createFramebuffer` / `deleteFramebuffer` / `bindFramebuffer` / `framebufferTexture2D` / `checkFramebufferStatus` 与 `COLOR_ATTACHMENT0` / `DEPTH_ATTACHMENT` 常量；`getParameter(FRAMEBUFFER_BINDING)` 返回当前 JS FBO 句柄，canvas 显示读回前临时切回默认 framebuffer。纹理源新增 `<img>`（复用页面图片解码缓存）与 `ImageData`（含 `getImageData()` 返回的普通数组），`texImage2D` / `texSubImage2D` 共用 DOM 源分支。多纹理扩到最多 4 个 `sampler2D`：link 时按 fragment 中实际出现的采样器分配槽位，`uniform1i` 更新对应纹理单元，draw 前逐槽位取绑定纹理，fragment 按分量相乘；只覆盖共用同一组 texcoord 的乘法组合，不做任意 GLSL。验收四页全 PASS：`tests/webgl_fbo.html` 输出 `PASS status=36053 bound=7 default=0 fbo=0,255,0,255 center=0,255,0,255 error=0`；`tests/webgl_multitex.html` 输出 `PASS center=0,128,0,255 error=0`；`tests/webgl_imagedata.html` 输出 `PASS size=2x2 center=0,255,0,255 error=0`；`tests/webgl_image_source.html` 输出 `PASS center=229,57,53,255 error=0`。原贴图页、三角形页、Web API 冒烟与六条 lane 全回归通过。

边界：不做通用/任意 GLSL，多采样器必须是同一组 UV 的乘法组合；FBO 颜色附件只支持 `COLOR_ATTACHMENT0`，深度附件仅透传，不做 renderbuffer / 多重采样 / MRT；`<img>` 纹理源走同步解码缓存，不追求浏览器异步加载与 CORS 语义；Android 侧当前仓库没有平台壳/EGL 构建分支，按“GLES 不可用则 PortableGL+shim”的口径走软件后端，原生 GLES 直通路径未启用。


## 阶段 65：受限 GLSL 解释器（解释器优先，shim 回退）
- 新增 `src/glsl_eval.{h,cpp}`：词法/语法 -> AST -> 逐像素求值，不依赖 PortableGL；`webgl_host.cpp` 的 link 改为先尝试解释器，失败再回退旧 shim。
- 方言：`attribute/uniform/varying/const`、`void main()` / `void main(void)`、`float/vec2/vec3/vec4/mat2/mat3/mat4/sampler2D`、四则与 swizzle、构造器、`texture2D`、`mix/clamp/min/max/step/smoothstep/dot/length/normalize/pow/sin/cos` 等简单内置、局部变量、赋值、`if/else` 与 `discard`；不支持循环、自定义函数、数组/结构体。
- 运行时：attribute 按 location 从 `pgl_vec4` 取，uniform 按现有 `data[]` 偏移取，varying 按 vertex 声明顺序分配 float 槽位；`texture2D` 通过 C helper 调 PortableGL，沿用现有纹理单元绑定。
- 验收 `tests/webgl_glsl.html`：`PASS center=0,0,255,255 corner=0,0,255,255 error=0 info=GLSL 解释器 link ok`，覆盖 `mix`、`if`、局部变量与 `main(void)`；原贴图/三角形/FBO/多纹理/ImageData/图片源/Web API 与六条 lane 全部通过。
- 边界：不是通用 GLSL；无循环、自定义函数、数组/结构体、任意 uniform/纹理组合；解释器每像素走 AST，性能优化后续再把 IR 降到 SLJIT。

## 阶段 66：受限 GLSL 循环、函数与 fragment 内置

- `src/glsl_eval.{h,cpp}`：语法补 `for/while/do`、前缀/后缀 `++/--`、按值传参的简单自定义函数（参数支持 `in` / `const`，明确拒绝 `out` / `inout` 和数组参数）、块级局部作用域；函数调用最多 32 层，循环超过 1000000 次按运行时错误处理，防死循环。
- 运行时补 `gl_FragCoord`（从 PortableGL `Shader_Builtins` 传 xyzw）与 `gl_FrontFacing`；`glsl_run_fragment` 增加 `frag_coord[4]` 和 `front_facing` 两个参数，宿主 `webgl_fragment_shader` 同步传入。
- 内置补 `sign/trunc/round/exp2/log2/inversesqrt/distance/cross/faceforward/reflect/refract/atan(y,x)`，并把 `abs/floor/ceil/fract/sin/cos/...` 改为向量逐分量；`pow` / `mod` 支持向量。
- 静态校验扩到用户函数体：未调用的坏函数也会在 link 阶段报错；`glsl_uses_discard` 同时扫描函数体，函数里 `discard` 也能把 PGL program 的 discard 标志置真。
- 验收页 `tests/webgl_glsl_features.html`：全屏四边形，fragment 用 `calc()` 里的 `for/while/do` 与 `k++` 得到 0.42，用 `gl_FragCoord.x` 分左右、用 `gl_FrontFacing` 分支，并把新向量内置汇总到 `e`；输出 `PASS left=25,107,229,255 right=25,204,132,255 error=0 info=GLSL 解释器 link ok`。当前全屏四边形的绕序被 PortableGL 判为背面，页内按 false 分支断言；`gl_FrontFacing` 仍是从 PGL builtins 透传。
- 回归：`webgl_texture` / `webgl_triangle` / `webgl_fbo` / `webgl_multitex` / `webgl_imagedata` / `webgl_image_source` / `webgl_glsl` / `webgl_glsl_features` 全部 PASS；`web_api_smoke` 加 `--settle 1500` 后 `PASS ... worker-close-after=ok|ms=427`。
- 六条 selftest 从 `build` 目录启动，真实退出码全 0：`--selftest-ui`、`--selftest-tabs`、`--selftest-js`（`webglance.exe`），`--selftest-frame`、`--selftest-frame-dynamic`、`--selftest-input`（`webglance_embed_host.exe`）。
- 边界：仍不是完整 GLSL；不接数组/结构体、纹理数组、`out/inout`、递归、`gl_PointCoord`、`gl_FragDepth`、任意 uniform/纹理组合；函数参数按值传递，没有引用/指针语义；解释器仍逐像素走 AST，未接 SLJIT。

## 阶段 67：WebGL2 Lite 第一版（门面 + PortableGL 映射 + GLSL3 简单重写）

- 上下文门面：`getContext("webgl2")` 返回可用上下文，`WebGL2RenderingContext` 与 `WebGLRenderingContext` 共用同一套对象/方法表/proto，`instanceof WebGL2RenderingContext` 成立；同一 canvas 已有 WebGL 上下文时，请求类型不匹配返回 `null`，WebGL1 路径保持降级可用。`drawingBufferWidth` / `drawingBufferHeight` 随 canvas `width` / `height` 同步。
- 宿主映射：`createVertexArray` / `bindVertexArray` / `deleteVertexArray` / `isVertexArray`、`vertexAttribDivisor`、`drawArraysInstanced` / `drawElementsInstanced`、`drawBuffers` / `readBuffer`、`createRenderbuffer` / `bindRenderbuffer` / `deleteRenderbuffer` / `renderbufferStorage` / `framebufferRenderbuffer`、`blitFramebuffer`、`clearBufferfv/iv/uiv/fi`、`texStorage2D`（转 `texImage2D`）、`texStorage3D` / `texImage3D` / `texSubImage3D`、`getBufferSubData`（缓冲区 CPU 副本）。`pgl_target` 补 `TEXTURE_3D` / `TEXTURE_2D_ARRAY` / `RENDERBUFFER` / `READ_FRAMEBUFFER` / `DRAW_FRAMEBUFFER` 与 cube face；`pgl_internal_format` / `pgl_color_attachment` / `pgl_framebuffer_attachment` / `pgl_renderbuffer_format` / `pgl_clear_buffer` / `pgl_filter` 统一翻译枚举；未知/不支持的 cap（`SAMPLE_ALPHA_TO_COVERAGE` / `SAMPLE_COVERAGE` / `RASTERIZER_DISCARD`）直接忽略，不把 WebGL 数值丢给 PortableGL。
- GLSL3 重写：`gl->webgl2` 时先 `strip_comments`，再 `normalize_glsl3`，再 `strip_preprocessor`。去掉 `#version` / `precision` / 整行 `layout(...)` / `flat|smooth|centroid|noperspective|invariant` 前缀；vertex `in` → `attribute`、vertex `out` → `varying`，fragment `in` → `varying`；fragment 全局 `out vec4 x` 删除声明并把 `x` 替换为 `gl_FragColor`；`texture()` / `textureLod` / `textureGrad` → `texture2D()`。数组、结构体、复杂宏、多颜色输出仍不接。
- 验收 `tests/webgl2_smoke.html`：`getContext("webgl2")`、`instanceof`、GLSL3 link、VAO、`texStorage2D` + `texSubImage2D`、颜色纹理 + depth renderbuffer 的 FBO、`drawBuffers` / `readBuffer`、`clearBufferfv`、`drawArraysInstanced`、`READ_FRAMEBUFFER` → 默认 `DRAW_FRAMEBUFFER` 的 `blitFramebuffer`、`getBufferSubData`、`texStorage3D` / `texSubImage3D` 一次跑通；输出 `PASS webgl2=true fbo=8cd5 fpixel=0,255,0,255 pixel=0,255,0,255 buf=ok error=0 version=WebGL 2.0 (webglance WebGL2 Lite) shading=WebGL GLSL ES 3.00 (webglance 受限解释器)`，截图 `build/_s67_webgl2_smoke.png` 为 320×240 绿色块。
- three.js 验证：`build/_three2_demo.html` 用 r128 `THREE.WebGLRenderer` + `canvas.getContext("webgl2")` + `RawShaderMaterial`（GLSL3，`layout(location=0/1) in`、`out vNormal`、`out fragColor`）渲染 `BoxGeometry`，透视相机、深度测试、逐像素着色均工作；输出 `three.js 128 webgl2 render ok center=0,255,0,255 error=0 version=WebGL 2.0 (webglance WebGL2 Lite) shading=WebGL GLSL ES 3.00 (webglance 受限解释器)`，截图 `build/_three2_demo.png` 为红/绿/蓝三面立方体。
- 回归：`webgl_texture` / `webgl_triangle` / `webgl_fbo` / `webgl_multitex` / `webgl_imagedata` / `webgl_image_source` / `webgl_glsl` / `webgl_glsl_features` 全部 PASS；`web_api_smoke` 加 `--settle 1500` 后 `PASS ... worker-close-after=ok|ms=332`。六条 selftest 从 `build` 目录启动，退出码全 0。
- 边界：这是 WebGL2 Lite，不是 conformance；UBO、sampler object、fence、transform feedback、浮点/压缩纹理先返回空或 no-op；`MAX_DRAW_BUFFERS` 报 1，MRT 只保证 `COLOR_ATTACHMENT0` 单颜色附件；`glRenderbufferStorage` 只接 depth/stencil，颜色 renderbuffer 不支持；`texStorage2D/3D` 忽略 `levels`，只建 level 0；GLSL3 只做源码形状重写，不接数组/结构体/多输出；仍然跑不动 three.js 内置 `MeshStandardMaterial` 的完整 PBR/阴影后处理路径，但 RawShaderMaterial 的 3D demo 已成立。

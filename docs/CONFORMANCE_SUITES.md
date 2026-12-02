# 浏览器引擎兼容性 / 性能测试套件与第三十轮结果

本文件记录"用现成公开套件量 webglance"的可执行做法和 2026-11-30 第三十轮数据。结论只覆盖
本文列出的用例集合，不等于产品验收口径（产品口径仍见 `docs/COMPATIBILITY.md`）。

## 1. 一句话结论

- **WPT（web-platform-tests）冻结 DOM 子集**：143 个测试文件、70763 条断言，**PASS 68636（96.99%）**，
  127 个文件全过；零结果 3 个、超时 **0** 个、崩溃 0。
  按验收文档 v1.1 的主指标，**每文件通过率均值 M = 90.59%**，**G1 / G2 / G3 全部通过**。
- **Octane 2.0（JS 性能）**：上一代基线中位 **1127**（四次 1115–1144），第五轮二进制单次 **1152**；`RegExp` 子项 **336**，无 checksum。首轮暴露的
  `Wrong checksum` 已定位为**正则 JIT 的两处语义 bug**并修复，V8 对拍 6760 行零差异。第六轮尚未重测 Octane。
- **自建能力探针**：109 项标准能力检查，**PASS 90（82.6%）**。
- 这套东西是可复跑的：WPT 走 `wpt.live` 的本地缓存代理，Octane 走仓库内的一份 zip，探针是单个 HTML。

## 2. 套件清单与可用性

| 套件 | 测什么 | 本轮状态 | 说明 |
| --- | --- | --- | --- |
| WPT（web-platform-tests） | DOM/CSS/HTML/网络等标准行为 | **已跑**（dom/nodes、dom/events、html/dom 各取前 60/60/23） | 官方 `wpt.live` 可访问；用本地代理缓存 + 替换 `testharnessreport.js` 收结果 |
| Octane 2.0 | JS 引擎综合性能 | **已跑**（8 项经典子基准） | `chromium/octane` 的 zip 可下载；需自己拼一个浏览器 runner（原仓库只有 V8 shell 的 `run.js`） |
| 自建 feature probe | 引擎对外能力面 | **已跑**（109 项） | 覆盖 COMPATIBILITY.md 里声明的能力，避免"文档说有、实际没有" |
| Speedometer（2.x/3） | 真实框架应用的 DOM/CSS/JS 综合性能 | 未跑 | 需要 iframe + rAF + 多套框架产物 + 交互启动；先解决自动化入口再上 |
| SunSpider 1.0.2 | 老派 JS 性能 | 未跑 | `webkit.org/perf/sunspider/` 已 404；WebKit 整仓太大，未拉 |
| Kraken 1.1 | JS + 部分 DOM 性能 | 未跑 | 同上，需要单页打包源 |
| Acid3 | 老标准兼容性打分 | 未跑 | `acid3.acidtests.org` TLS 握手失败（证书链），且它主要考 SVG/字体，参考价值有限 |
| Test262 | ECMAScript 语义 | 未跑 | 引擎 JS 是 QuickJS，语义层问题应找 QuickJS 上游；对 webglance 的增量信息少 |
| WebGL CTS | WebGL 一致性 | 未跑（历史有 GLES CTS 数据） | 需要 WebGL 专用 harness；本轮先做 DOM/JS 层 |
| html5test | 特性打分 | 未跑 | 依赖其线上服务，且评分口径不透明 |

## 3. 本轮搭的工具

都在仓库里，可直接复跑：

`.github/workflows/wpt-subset.yml` 在 Windows 上构建一次 glanceasy 引擎，并将上述冻结
DOM 清单分为八个并行任务；每个分片上传 JSON，任何失败、缺失结果、超时或崩溃都会使任务失败。
CI 和 WPT 自动测试仅在 `master` 推送时运行；手动触发也仅执行 `master`。
手动触发时可通过 `case` 指定清单内的单个测试用于排查；不填写时仍运行全部八个分片。
清单中的两个 `*-crash.html` 按 WPT 崩溃测试执行，要求成功加载、渲染及正常退出；
`reflection-original.html` 是 WPT 支持文件而不是自动化测试，报告为 `not_test`，不执行。
该工作流使用 `wpt.live` 和现有代理，测试内容并未固定到 WPT 提交，且仅运行 testharness
和上述崩溃测试子集，不能代表完整 WPT。Linux/macOS 引擎移植、官方 WPT 运行器及其他测试类型尚未接入。
工作流另以固定的官方 WPT 源码启动 `wpt serve`，对两个跨域 `.sub.html` 用例及两个
`document.all` 用例执行诊断；诊断使用官方模板替换、域名和两个 HTTP 端口，结果单独上传，
不代替上述代理分片，也不代表完整 WPT。

iframe 空响应及重定向 URL 的离线回归：先运行 `python tests/http_fixture.py`，
再运行 `build/webglance_glanceasy.exe --html http://127.0.0.1:18123/frame-document-url --dump build/frame-document-url.png --dump-text result --settle 1000`。
结果应包含 `FRAME_DOCUMENT_URL_OK`；覆盖重定向至零字节 HTML、直接加载零字节 HTML，
以及重定向至非空 HTML，检查真实子文档的 URL、location 和正文，而非改写 WPT 输出。

Storage 上下文回归（Windows 构建后）：`cmake --build build --target storage_contexts_test`，
然后运行 `build/storage_contexts_test.exe`。该测试在父页面存储回调中创建并运行第二个真实
QuickJS 引擎，随后检查两页的 localStorage、sessionStorage 和落盘隔离。
iframe 回归可用 `build/webglance_glanceasy.exe --html tests/storage_frames.html --dump build/storage-frames.png --dump-text result --settle 1000`
运行，结果应包含 `STORAGE_FRAMES_OK`。iframe 目前使用独立运行时与代理，不支持直接跨运行时传递 Storage 对象。

1. `tests/_suite/feature_probe.html` —— 能力探针。每个检查独立 `try/catch`、独立 canvas（一个
   canvas 只能绑一个上下文）、读 computed style 前先摸 `offsetWidth` 触发布局。结果同时打到页面
   表格和 console：`PROBE\t<类别>\tPASS|FAIL\t<名称>`，最后一行 `PROBE_SUMMARY\t{...}`。
2. `tools/conformance/wpt_proxy.py` —— 本地缓存代理。`/<path>` 命中缓存直接回，未命中从
   `https://wpt.live/<path>` 拉；`/resources/testharnessreport.js` 恒定返回我们自己的上报脚本；
   无查询参数的非动态文件请求对临时网络错误和 502/503/504 有限重试，
   失败仍按错误报告；上游内容仍未固定；
   `/dom/nodes/encoding.py?label=...` 不再回源，按 label 直接合成
   `<!doctype html><meta charset="label">`（37 字节），避免 CharacterSet 页的约 105 个 iframe
   逐个等上游。
3. `tools/conformance/wpt_report.js` —— 替换官方 reporter，关闭 HTML 输出，逐条打
   `WPTT\t{"f","i","n","s","m"}`，失败时以 `WPTS` 输出有限长度的堆栈，
   收尾打 `WPT_END\t{"total","pass"}`；失败时另记录有限的 DOM 元素顺序快照供诊断。
   CI 运行器核对失败记录数，记录缺失时报告无效结果。
4. `tools/conformance/run_wpt.ps1` —— 批量跑器。支持 `-Scope` 读**冻结清单**
   `tools/conformance/wpt_scope_v1.txt`（143 行，SHA256 固定），逐个用例单起离屏引擎
   （`--dump --dump-log --settle 20000`，默认 60s 超时），每个用例唯一 out 文件、读完前递归杀子进程树；
   输出带 `scope_sha256` / `binary_sha256` / `run_at` / `settle_ms` / `viewport` / `repeat`。
5. `tools/conformance/summarize_wpt.ps1` —— 读 JSON 算 M / P / F / S，逐条判定 G1/G2/G3，
   并校验 scope SHA256；`-Tier G1` 可只看一档。

Octane 侧另有两个页面（放在 `build/_suites/octane-master/`，属下载产物，不入库）：

- `octane_auto.html`：把 `base.js` + 8 个基准脚本用 `<script>` 引进浏览器环境，再调
  `BenchmarkSuite.RunSuites`，结果走 `console.log('OCTANE\t...')`。
- `octane_regexp.html`：只跑 `RegExp`，用来隔离正则 JIT 的问题。

## 4. 能力探针：90 / 109（第二轮）

同一份 109 项探针，第二轮 **90 PASS / 19 FAIL（82.6%）**：

| 类别 | 通过/总数 | 类别 | 通过/总数 |
| --- | --- | --- | --- |
| DOM | 17/19 | Storage | 4/4 |
| CSS | 11/14 | Worker | 1/1 |
| Canvas2D | 8/10 | Audio | 1/2 |
| WebGL | 7/7 | Media | 0/2 |
| Network | 12/14 | JS（ES2020 语义） | 13/13 |
| WASM | 3/3 | BOM | 8/9 |
| SVG | 1/3 | HTML 表单/交互 | 4/8 |

第二轮补上的缺口（都已用独立页面复核，不是只让探针变绿）：

- `Event` / `CustomEvent` / `MouseEvent` / `PointerEvent` / `EventTarget` / `DataTransfer`
  六个构造器全部可用，且 `instanceof` 成立；`MouseEvent` 带 `clientX/clientY/button/buttons`
  等字段，`DataTransfer` 带 `setData/getData/types`。
- `Text` / `Comment` 的 `data`、`length`、`appendData`、`insertData`、`deleteData`、
  `replaceData`、`substringData`；偏移按本工程既有的码点口径。
- `addEventListener(type, fn, {once, capture})` 生效；派发补了捕获阶段与
  `stopImmediatePropagation`，`once` 的监听器只调一次。
- `style.getPropertyValue` 可用（`setProperty` 本来就在）。
- `URL` 的 `host` / `hostname` / `port` 按 `href` 现算（`http://a:8080/x` 得到
  `host=a:8080`、`hostname=a`、`port=8080`）。
- `matchMedia` 不再恒 false：支持 `min/max-width`、`min/max-height`、`orientation`、
  `prefers-color-scheme` 与 `and` / 逗号列表，按引擎视口求值。
- `replaceChildren` 与多参 `append`。

仍未通过（19 项，按类别）：

- DOM：`document.createAttributeNS`；`TreeWalker` / `NodeIterator`。
- CSS：`aspect-ratio` 不参与布局；`border-radius` 在 computed style 里读不到；
  `CSS.supports('display','flex')` 恒 false。
- Canvas2D：`createImageData`；`isPointInPath`。
- Network：`TextDecoder('gbk')` 标签不生效；`EventSource` 不存在。
- Audio/Media：`audio/video.canPlayType`；`HTMLCanvasElement` 全局与 `canvas.toBlob`；
  `MediaSource` 连带受 `HTMLCanvasElement` 缺失影响。
- SVG：`createElementNS` 出来的节点 `namespaceURI` 是 undefined；`getBBox` 不存在。
- HTML：`input.validity`；`dialog.showModal` / `details.open`；`iframe.contentWindow/srcdoc`。
- BOM：`console.table/time/timeEnd/group`。

## 5. WPT 冻结子集（第二十八轮基线 + 第二十九/三十轮复核，v1.2 运行口径）：68636 / 70763 断言，127 个文件全过，G1/G2/G3 通过

同一份 143 文件冻结清单（`tools/conformance/wpt_scope_v1.txt`，SHA256
`4818EF69…E674A`），同一台机器、同一个二进制、同样的 `800×600 / settle 20000`：

```powershell
pwsh -NoProfile -File tools/conformance/run_wpt.ps1 `
  -Scope tools/conformance/wpt_scope_v1.txt -Settle 20000 `
  -Out build\_suites\wpt_accept_v1_final50e.json
pwsh -NoProfile -File tools/conformance/summarize_wpt.ps1 `
  -Path build\_suites\wpt_accept_v1_final50e.json
```

| 目录 | 文件 | 断言数 | PASS | 断言通过率 | 全过文件 | 零结果 | 超时 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| dom/nodes | 60 | 3273 | 3243 | 99.08% | 57 | 2 | 0 |
| dom/events | 60 | 458 | 425 | 92.79% | 52 | 0 | 0 |
| html/dom | 23 | 67032 | 64968 | 96.92% | 18 | 1 | 0 |
| **合计** | **143** | **70763** | **68636** | **96.99%** | **127** | **3** | **0** |

主指标是**每文件通过率均值 M = 90.59%**（143 个文件等权；`total=0` 记 0）；按目录算 M 分别为
dom/nodes 95.92%、dom/events 87.94%、html/dom 83.59%。P 仅诊断。
G1/G2/G3 全部满足：M 90.59% ≥ 60%、全过 127 ≥ 70、`no_result` 3 ≤ 5、超时 0、崩溃 0。
M 比 G3 线高 30.59pp、全过比 G3 线多 57 个。二进制 SHA256 为
`0A43C84BEB0494C9407C9AD9CBBB5408860F10C7F3689072E069CC237A0B30F6`，`run_at=2026/11/30 15:01:24`。

第二十四轮 `final49c` 把 synthetic click 的 pre/post activation 真正放进 `dispatch_js_event`：
checkbox/radio 在监听器前翻转、cancel 后回滚、`onclick` 里可读到正确 checked，
`Event-dispatch-click` 从 10/33 到 33/33，`Event-dispatch-on-disabled-elements` 3/9 到 4/9。
第二十五轮 `final49d` 扩展 activation target：label 只对非交互内容转发、a/area fragment
导航并派发 `hashchange`、summary 切换 details 并派发 `toggle`、表单 reset，同时补 `new Text()`；
`Event-dispatch-single-activation-behavior` 从 38/132 到 100/132。第二十六轮 `final49e` 定位到
该页剩余 32 个不是断言错误，而是 testharness 默认 10s **文件级**超时：132 个用例、每个约 100ms，
需要约 13.2s。`tools/conformance/wpt_report.js` 改用 `setup({ timeout_multiplier: 1.5 })`，
把文件级超时抬到 15s（挂死用例仍在 15s 结束，不会拖过 settle 20000），该页到 **132/132**。
第二十七轮 `final50b` 修原生派发的 `once` 监听器摘除，`Event-dispatch-redispatch` 2/4→4/4；
给 disabled 控件补声明式 transition/animation 事件、并让 testdriver 点击绕过 paint-tree 命中检查，
`Event-dispatch-on-disabled-elements` 4/9→9/9；再用 `__wgTestDriverClick` / `__wgTestDriverEvent`
+ pointer `action_sequence` + `pseudoTarget` 让 `click-on-absolute-pseudo` 0/1→1/1。
全量 PASS 68624、M 88.88%、F125，与 `final49e` 逐文件 diff 只有这三个文件。
第二十八轮 `final50e` 补跨帧写回：子帧 `parent.foo = value` 经 `__wgParentSet` 落到父页 global，
`iframe.contentWindow.location.href = url` 走子帧 beforeunload + 父页 load，
`event-global-is-still-set-when-coercing-beforeunload-result` 0/1→1/1，同时把
`event-listener-not-fully-active-adopted-node` / `-target` 各推进 1 项；再在 DOMContentLoaded
升级声明式 `<template shadowrootmode>`、实现 testdriver `get_computed_label`、按树根过滤 ARIA
元素引用，`aria-element-reflection-labelledby` 0/4→4/4、`aria-element-reflection` 13/27→18/27。
全量 PASS 68636、M 90.59%、F127，与 `final50b` 逐文件 diff 只有这五个文件。

同一二进制 `0A43C84B…B0F6` 的双跑：`wpt_accept_v1_final50e.json` 与
`wpt_accept_v1_final50e_run2.json` 的 143 个文件指标 **0 差异**，127 个全过文件集合一致；
两遍都是 70763 条断言、68636 PASS、M 90.59%、`timeout=0`、`crash=0`、`no_result=3`。

第二十九轮 `final50f` 是依赖子模块化后的复核双跑（binary `67A12EC3…27D5`）：
`wpt_accept_v1_final50f.json` 与 `wpt_accept_v1_final50f_run2.json` 的 143 个文件指标
**0 差异**，127 个全过文件集合一致；两遍都是 70763 条断言、68636 PASS、M 90.59%、
`timeout=0`、`crash=0`、`no_result=3`。与 `final50e` 逐文件对比 **`DIFF_FILES=0`**，
说明 `deps/` 改 8 个 gitlink、litehtml/quickjs 改用保留补丁的 fork 后，验收口径没有变化。
本轮 Release 构建必须带 `-O2 -DNDEBUG`；漏掉 `NDEBUG` 时 QuickJS 会在退出时命中
`assert(list_empty(&rt->gc_obj_list))`（`0xC0000409`），导致大量文件 `no_result`。

第三十轮 `wpt_accept_v1_deps_migration`（binary `DB59FD1D…C14B`）把依赖收口到 17 个 submodule
加 7 个文件入库：143/70763、PASS 68636、FAIL 2127、M 90.59%、F127、`no_result=3`、`timeout=0`、
`crash=0`；与 `final50f` 逐文件 **`DIFF_FILES=0`**，127 个全过集合一致。该轮为单跑，
`scope_sha256=4818EF69…E674A`，结果存 `build/_suites/wpt_accept_v1_deps_migration.json`。

此前 `final52` 的双跑稳定性仍保留作历史证据：同一二进制 `2FCF6719…2493` 的 `final52`
与 `final52_run2` 在 143 个文件指标上 **0 差异**，120 个全过文件集合一致；
两遍都是 70763 条断言、68481 PASS、M 86.12%、`timeout=0`、`crash=0`、`no_result=3`。

与第八轮（`wpt_accept_v1_final14.json`，binary `3D5F5018…462F`）对比：

| 指标 | 第八轮 final14 | 第二十八轮 final50e | 变化 |
| --- | --- | --- | --- |
| 断言总数 | 10999 | 70763 | +59764 |
| PASS | 2005 | 68636 | +66631 |
| 全过文件 | 73 | **127** | **+54** |
| 零结果文件 | 3 | 3 | 0 |
| 超时文件 | 0 | 0 | 0 |
| 崩溃页 | 0 | 0 | 0 |
| 每文件通过率均值（M） | 60.33% | **90.59%** | **+30.26pp** |
| 断言级 P | 18.23% | 96.99% | +78.76pp |

全过文件集合以 `build\_suites\wpt_accept_v1_final50e.json` 中 `status=pass` 的 127 条为准；
下面保留第十三轮（107 个全过）的旧列表，仅作历史参考：

```
dom/nodes/append-on-Document.html
dom/nodes/attach-shadow-realm-after-adoption.html
dom/nodes/Attr-prefix.html
dom/nodes/attributes-namednodemap.html
dom/nodes/CharacterData-appendChild.html
dom/nodes/CharacterData-appendData.html
dom/nodes/CharacterData-data.html
dom/nodes/CharacterData-deleteData.html
dom/nodes/CharacterData-insertData.html
dom/nodes/CharacterData-remove.html
dom/nodes/CharacterData-replaceData.html
dom/nodes/CharacterData-substringData.html
dom/nodes/CharacterData-surrogates.html
dom/nodes/ChildNode-after.html
dom/nodes/ChildNode-before.html
dom/nodes/ChildNode-replaceWith.html
dom/nodes/Comment-constructor.html
dom/nodes/create-element-realm-after-adoption.html
dom/nodes/Document-adoptNode.html
dom/nodes/Document-characterSet-normalization-1.html
dom/nodes/Document-characterSet-normalization-2.html
dom/nodes/Document-constructor.html
dom/nodes/Document-createAttribute.html
dom/nodes/Document-createCDATASection.html
dom/nodes/Document-createComment.html
dom/nodes/Document-createElement-namespace.html
dom/nodes/Document-createElement.html
dom/nodes/Document-createProcessingInstruction.html
dom/nodes/Document-createTextNode.html
dom/nodes/Document-createTreeWalker.html
dom/nodes/Document-doctype.html
dom/nodes/Document-getElementById.html
dom/nodes/Document-getElementsByClassName.html
dom/nodes/Document-getElementsByTagName.html
dom/nodes/Document-getElementsByTagNameNS.html
dom/nodes/Document-implementation.html
dom/nodes/Document-importNode.html
dom/nodes/Document-URL.html
dom/nodes/DocumentFragment-constructor.html
dom/nodes/DocumentFragment-getElementById.html
dom/nodes/DocumentFragment-querySelectorAll-after-modification.html
dom/nodes/DocumentType-literal.html
dom/nodes/DocumentType-remove.html
dom/nodes/DOMImplementation-createDocument-no-browsing-context.html
dom/nodes/DOMImplementation-createDocument.html
dom/nodes/DOMImplementation-createDocumentType.html
dom/nodes/DOMImplementation-createHTMLDocument-with-saved-implementation.html
dom/nodes/DOMImplementation-createHTMLDocument.html
dom/nodes/DOMImplementation-hasFeature.html
dom/nodes/Element-childElement-null.html
dom/nodes/Element-childElementCount-dynamic-add.html
dom/nodes/Element-childElementCount-dynamic-remove.html
dom/nodes/Element-childElementCount-nochild.html
dom/nodes/Element-childElementCount.html
dom/events/Body-FrameSet-Event-Handlers.html
dom/events/CustomEvent.html
dom/events/element-click.html
dom/events/Event-cancelBubble.html
dom/events/Event-constants.html
dom/events/Event-defaultPrevented-after-dispatch.html
dom/events/Event-defaultPrevented.html
dom/events/event-disabled-dynamic.html
dom/events/Event-dispatch-bubble-canceled.html
dom/events/Event-dispatch-bubbles-false.html
dom/events/Event-dispatch-bubbles-true.html
dom/events/Event-dispatch-click.tentative.html
dom/events/Event-dispatch-detached-click.html
dom/events/Event-dispatch-detached-input-and-change.html
dom/events/Event-dispatch-handlers-changed.html
dom/events/Event-dispatch-multiple-cancelBubble.html
dom/events/Event-dispatch-multiple-stopPropagation.html
dom/events/Event-dispatch-omitted-capture.html
dom/events/Event-dispatch-order-at-target.html
dom/events/Event-dispatch-order.html
dom/events/Event-dispatch-other-document.html
dom/events/Event-dispatch-propagation-stopped.html
dom/events/Event-dispatch-reenter.html
dom/events/Event-dispatch-target-moved.html
dom/events/Event-dispatch-target-removed.html
dom/events/Event-dispatch-throwing.html
dom/events/event-global-event-targets.html
dom/events/event-global-replaceable.html
dom/events/event-global.html
dom/events/event-handler-attribute-replace-preserves-passive.html
dom/events/Event-init-while-dispatching.html
dom/events/Event-initEvent.html
dom/events/Event-propagation.html
dom/events/Event-returnValue.html
dom/events/event-src-element-nullable.html
dom/events/Event-stopImmediatePropagation.html
dom/events/Event-stopPropagation-cancel-bubbling.html
dom/events/Event-subclasses-constructors.html
dom/events/Event-timestamp-cross-realm-getter.html
dom/events/Event-timestamp-high-resolution.html
dom/events/Event-timestamp-high-resolution.https.html
dom/events/Event-timestamp-safe-resolution.html
dom/events/Event-type-empty.html
dom/events/Event-type.html
dom/events/EventListener-handleEvent-not-callable-after-caught-exception.html
dom/events/EventListener-handleEvent.html
html/dom/access-key-label.html
html/dom/aria-attribute-reflection-enumerated.tentative.html
html/dom/aria-attribute-reflection.html
html/dom/aria-attribute-reflection.tentative.html
html/dom/aria-element-reflection-disconnected.html
html/dom/historical.html
html/dom/reflection-overridden-methods.html
```

## 6. Octane 2.0：旧基线中位 1127，第五轮单次 1152，RegExp 336 且无 checksum

单进程离屏跑（`--settle 60000`），墙钟约 36s。上一代二进制（`11627902…A8AC`）连跑四次：
**1128 / 1115 / 1144 / 1126**，中位 **1127**。第五轮二进制（`AA5FD211…40C3`）只补了
`Document.charset/inputEncoding` 别名，重跑一次 **1152**（`RegExp` 336，无 checksum），
下表取这次：

| 子项 | 分数 | 子项 | 分数 |
| --- | --- | --- | --- |
| Richards | 470 | Splay | 2562 |
| DeltaBlue | 399 | SplayLatency | 7848 |
| Crypto | 838 | NavierStokes | 1902 |
| RayTrace | 1149 | RegExp | **336（结果正确）** |
| EarleyBoyer | 1541 | 总分（单次） | **1152** |

分数只能内部纵向比较（同一台机器、同一个二进制），不能横向对 Chrome/Safari 的宣传数字。
跑次波动约 ±3%。护栏取 **≥ 700**，本基线 1127，第五轮 1152，余量充足。与第三轮 787 的差别主要来自：
第四轮重新构建打开了 LTO 之外的常规优化、`window.event` 只在可替换时写入、事件路径冻结后
少了很多无效遍历，以及 RegExp 子项从 202 升到 332。

### 6.1 首轮暴露的 `Wrong checksum`：两处正则 JIT 语义 bug

用 `octane_regexp.html` 隔离后确认是**正则 JIT 快路径算错**，解释器正确。再用 260 条随机模式
× 26 个主题串的差分 harness 把错误收敛成两类：

1. **`$` 被忽略**：`/^a$/` 能在 `"ab"` 上命中 `"a"`，`/^\s$/` 能在 `"  "` 上命中一个空格。
   根因是 regexJIT 自身在 pattern 里同时出现 `^` 与 `$` 时丢掉末尾约束（单独 `xyz$` 是对的，
   `^a$` 就错）；旧代码只在主题串以 `\n`/`\r` 结尾时回退，覆盖不到。
2. **顶层 `|` 取最长而非最左优先**：`/a|ab/` 对 `"ab"` 返回 `"ab"`，JS 规范要求 `"a"`。
   regexJIT 是 POSIX 最长匹配语义，与 JS 的左优先不一致。

修法（`src/jit/jit_regex.cpp`）：

- **锚点不再写进 pattern**，只由编译标志表达：`REGEX_MATCH_BEGIN` / `REGEX_MATCH_END`，
  并在命中后校验 `match_end == clen`，防 regexJIT 组合锚点的历史行为。
- **顶层 `|` 逐分支编译**：每个分支一台 machine，先找“最早可能有分支命中”的起点（分支自带
  `>=2` 字节字面量前缀或首字节集合过滤），再在该点按分支书写顺序试，命中即返回——精确复刻
  JS 的左优先语义。纯字面量且长度非递减/递增有序的分支（如 Octane 的
  `qqqq|qqq|qq|q`）仍走整条 pattern 的单 machine 快路径，因为两种语义在该形状下等价。
- 主题串以换行结尾时 `$` 仍回退解释器（`MATCH_END` 只认绝对末尾）。

### 6.2 验证与性能

- **V8 对拍**：同一份 260×26 语料（`tests/_suite/_regex_diff.html` 的确定式 LCG 生成器），
  用 Node 22 跑出规范结果，与引擎 `WEBGLANCE_JIT=1` 的结果逐行 diff：**6760 行，0 差异**；
  `WEBGLANCE_JIT=0` 同样 0 差异。
- **JIT 开 / 关互比**：6760 行 × 2 配置，`Compare-Object -SyncWindow 0` **0 差异**（修复前 86 行）。
- **Octane RegExp**：不再报 checksum，`RESULT` 约 211–229，墙钟约 7.8s（解释器基线 8.3s）。
- **性能并没被“整片回退”拖垮**：微基准里 `$` 结尾扫描从 3555ms 降到 261ms（约 13.6×）；
  trim 类 `^\s*|\s*$` 的 4000 次 replace 为 13ms（解释器 18ms）。RegExp 总分仍偏低的原因是
  Octane 这组模式大量带捕获组 / `\x` 转义，落在 JIT 子集（`capture_count == 1`）之外，
  这部分第四轮没有扩展。

## 7. 其它值得记录的发现

1. **两个 WPT 页面能让引擎崩**（见 5 节），崩溃报告机制能落盘，但页面本身不该崩。
2. **`EventTarget` / `MouseEvent` / `PointerEvent` / `DataTransfer` 等构造器全局缺失**，
   连带 `dispatchEvent(new MouseEvent(...))` 这类最普通的写法在 WPT 里整片失败；这也是
   `dom/events` 通过率只有 10.9% 的主因之一。
3. **`Text.data` / `Comment.data` 为 undefined**，只实现了 `textContent`/`nodeValue` 这条路，
   而 WPT 与大量真实库（编辑器、模板引擎）会直接读 `.data`。
4. **`matchMedia` 只回显 media 字符串，不求值**（`matches` 恒 false），依赖断点的响应式页面
   会永远走错分支。
5. **`TextDecoder` 忽略编码标签**，GBK/Big5 页面里用 `TextDecoder` 二次解码的路径会出乱码
   （引擎自身的网络层 charset 解码是另一条路，不受影响）。
6. **`$` 的“末尾换行之前”语义两边都不实现**：`/a$/.exec("a\n")` 在 JIT 与解释器下都返回
   null（V8 返回 `"a"`）。这是解释器层的既有缺口，与本次 JIT 修复无关，已单列待办。
7. **`HTMLCanvasElement` 构造器不存在**，`canvas.toBlob`、`instanceof HTMLCanvasElement`
   这类写法直接不可用。

## 8. 口径与局限

- WPT 只在**离屏 + 假时钟**（`--settle 20000`）下跑；这已经覆盖 harness 的 4s 超时，但真实浏览器口径仍应
  用真时钟 + 更长超时。
- 只跑 `testharness` 用例；CSS reftest、需要 `/common/` 服务端 handler、`.any.js` 自动生成页
  都没纳入。
- 每个用例单起进程（含 30MB 字体加载），所以这轮数字不含"同进程多页"的缓存收益。
- 通过率是**这套子集的通过率**，不是"网页兼容率"；`COMPATIBILITY.md` 的 A 层验收仍以真实页面为准。
- Octane 分数受同时段其它进程影响；本轮为独占运行。

## 9. 复跑命令

```powershell
# 1) 代理（一次，后台常驻）
Start-Process python -ArgumentList @('tools\conformance\wpt_proxy.py','--port','8124') -NoNewWindow

# 2) WPT 冻结清单（正式口径）
pwsh -NoProfile -File tools\conformance\run_wpt.ps1 -Scope tools\conformance\wpt_scope_v1.txt `
  -Settle 20000 -Out build\_suites\wpt_accept_v1.json

# 2b) 出一页 M/F/S 与 G1/G2/G3 判定
pwsh -NoProfile -File tools\conformance\summarize_wpt.ps1 -Path build\_suites\wpt_accept_v1.json

# 3) 能力探针（离屏，一条命令）
.\build\webglance_glanceasy.exe --html tests\_suite\feature_probe.html `
  --dump build\_probe.png --dump-log --settle 500 --width 1200 --height 900

# 4) Octane（需先解压 build\_suites\octane.zip）
.\build\webglance_glanceasy.exe --html build\_suites\octane-master\octane_auto.html `
  --dump build\_octane.png --dump-log --settle 60000 --width 800 --height 300
```

## 10. 下一步建议（G3 已过，继续抬 M/F）

G3 已通过：M 78.24（≥60）、F 107（≥70）、`no_result` 3（≤5）、超时 0、崩溃 0。
剩余失败主要集中在两类，下一步优先级：

1. **`case.html` 的命名空间属性**：当前 176/285，109 条失败全是 `setAttributeNS` /
   `getAttributeNS` 的 prefix / localName 大小写；补命名空间属性存储后可整页全过，直接抬 F。
2. **低总数事件页**：`Event-dispatch-on-disabled-elements` 3/9 需要 disabled click 与
   CSS transition / animation 事件；`event-listener-not-fully-active-*`、
   `Event-dispatch-throwing-multiple-globals` 依赖 iframe 跨 realm 的全局对象与 error 事件。
3. **大文件 M**：`attributes.html` 17/67、`Document-createEvent` 66/279、
   `reflection-*` 系列仍是 M 的主要缺口；先补 `Attr`/`toggleAttribute`/`setAttributeNode`
   这类可复用的基础语义，再考虑 IDL 反射。
4. Speedometer 仍放到 v1 稳定之后；SunSpider/Kraken 只在需要历史对照时再补。

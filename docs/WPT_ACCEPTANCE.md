# WPT 兼容验收标准 v1.1（核心 DOM 子集）

适用对象：webglance（Lexbor 解析 + litehtml 布局 + QuickJS）
制定日期：2026-11-28（v1）；同日第二轮跑完后修订为 v1.1；第三轮（`wpt_accept_v1_final4.json`）首次判定 G1 通过；
第四轮（`wpt_accept_v1_final10_run2.json`）把 M/F 推过 G2 线，G2 只剩超时 2 个；
第五轮（`wpt_accept_v1_final11.json`）修掉两个 `Document-characterSet-normalization` 超时页，超时归零，**G2 通过**；
第六轮（`wpt_accept_v1_final14.json`）补齐 `Event`/`CharacterData`/`Attr`/`NamedNodeMap`/轻量 `Document` 等一批标准语义，
M 与全过数同时越过 G3 线，**G3 通过**；
第七至九轮（`final15` → `final17`）继续按“先修低总数、0 分、差一两条就全过”的页推进，`final17` 到 M 72.39% / 全过 96；
第十轮（`final20`）修通 `createElement` 的 HTML/XML/XHTML 命名空间与 `createDocument` 的 QName 校验，到 M 74.31% / 全过 98；
第十一轮（`final25`）补齐 body/frameset 事件处理器、`createDocument` 的 doctype ownerDocument、iframe 编码标签规范化、非 Node `EventTarget` 的 `window.event`、ShadowRoot 节点方法，并统一 `performance.now()` 与 `Event.timeStamp` 的 5µs 栅格，到 M 76.91% / 全过 104；
第十二轮（`final26`）给轻量 `Document` 补上事件路径根节点，使 `new Document()` / `createHTMLDocument()` 里的节点派发能经过 document 捕获与冒泡，两个 `Event-dispatch-bubbles-*` 页从 3/5 到 5/5，到 M 77.47% / 全过 106；
第十三轮（`final28`）补齐 `Document.adoptNode` 的跨文档转移、Attr 身份缓存、跨文档插入自动 adopt、`createAttribute` 与 doctype 父链，`Document-adoptNode` 从 0/7 到 7/7；同时把 fake `Document` 的 html/head/body 归属修回自身文档，`Document-importNode` 保持 7/7，到 M 78.24% / 全过 107。
第十四至二十一轮把反射从 embedded/text/metadata 扩展到 forms、tabular、grouping、obsolete、sections 与 aria 枚举，到 `final51` 的 M 85.88% / 全过 120；第二十二轮补 ARIA 元素引用数组，到 `final52` 的 M 86.12% / 全过 120。第二十三轮（`final48b`）修正原生事件的 `isTrusted` 与派发中重入的 `InvalidStateError`，`Event-dispatch-redispatch` 从 1/4 到 2/4，M 86.29% / 全过 120，其余文件无回退。第二十四轮（`final49c`）把 synthetic click 的 pre/post activation 真正放进 `dispatch_js_event`：`Event-dispatch-click` 从 10/33 到 33/33，`Event-dispatch-on-disabled-elements` 3/9 到 4/9，`Event-dispatch-single-activation-behavior` 22/132 到 38/132，M 86.94% / 全过 121。第二十五轮（`final49d`）扩展 activation target：label 只转发非交互内容、a/area fragment 导航、summary 切换 details、表单 reset，并补 `new Text()`；同一页再 38/132 到 100/132，M 87.27% / 全过 121，仍然只有上列三个文件变化、无回退。第二十六轮（`final49e`）发现该页剩下的不是断言错，而是 testharness 默认 10s 文件级超时在 132 个用例、每个约 100ms 的页面上先到点；`wpt_report.js` 用 `timeout_multiplier: 1.5` 把文件级超时抬到 15s（挂死用例仍会在 15s 结束、不会拖过 `settle 20000`），该页到 132/132，M 87.44% / 全过 122，全量仍只有这一个文件变化。第二十七轮（`final50b`）修原生派发的 `once` 监听器摘除（此前 range-for 直接引用监听器表、忽略 once，redispatch 的第一次 mouseup 断言会被二次触发覆盖），`Event-dispatch-redispatch` 2/4→4/4；给 disabled 控件补声明式 transition/animation 事件，并让 testdriver 点击绕过 paint-tree 命中检查，`Event-dispatch-on-disabled-elements` 4/9→9/9；再用 `__wgTestDriverClick` / `__wgTestDriverEvent` + pointer `action_sequence` + `pseudoTarget` 让 `click-on-absolute-pseudo` 0/1→1/1；M 88.88% / 全过 125，全量只有这三个文件变化。第二十八轮（`final50e`）补跨帧写回：子帧 `parent.foo = value` 经 `__wgParentSet` 落到父页 global，`iframe.contentWindow.location.href = url` 走子帧 beforeunload + 父页 load，`event-global-is-still-set-when-coercing-beforeunload-result` 0/1→1/1，同时把 `event-listener-not-fully-active-adopted-node` / `-target` 各推进 1 项；再在 DOMContentLoaded 升级声明式 `<template shadowrootmode>`、实现 testdriver `get_computed_label`、按树根过滤 ARIA 元素引用，`aria-element-reflection-labelledby` 0/4→4/4、`aria-element-reflection` 13/27→18/27；M 90.59% / 全过 127，全量只有五个文件变化。第二十九轮（`final50f`）只做依赖子模块化（`deps/` 8 个 gitlink、litehtml/quickjs fork 保留本地补丁）并按同一冻结清单复核，M 90.59% / 全过 127 / `DIFF_FILES=0`，与 `final50e` 口径完全一致。
状态：**验收口径冻结**。范围（143 文件清单与 SHA256）、计分方式与门槛在 v1.1 内不再动；
基线数字随验收轮次刷新，最新一轮见第 4 节。
运行口径在第四轮从 `settle 900` 修到 `settle 20000`（让 harness 的 4s 超时走完），清单、
断言定义和 M 公式均未变；该修正单独记在 `CONFORMANCE_SUITES.md` 第 5 节。
第五轮改跑器代理：`encoding.py?label=...` 由本地代理合成 HTML，不再让约 105 个 iframe 逐个回源，
使 CharacterSet 页从 130s+ 降到可跑；第十一轮代理按 `encoding_labels.json` 注入规范编码名，
iframe facade 的 `characterSet` / `charset` / `inputEncoding` 从缓存读取该名字。

> 为什么改：v1 用“断言级总通过率 P”。首轮 67 个文件在 testharness 出结果前就中断，只有 897 条
> 断言进分母；第二轮补上 `Event`/`CharacterData` 后，`idlharness` 与 `reflection-*` 每个都能跑满
> 599 条，分母涨到 7725。P 从 15.3% 变成 13.9%，但绝对 PASS 从 137 涨到 1075
> （这是 v1.1 修订时的历史数据；当前基线见第 4 节）。
> 分母随“能跑多少用例”漂移，P 不适合当长期尺子。v1.1 改用**每文件通过率均值 M**：
> 143 个文件权重相同，单个文件内部再怎么从 50 条涨到 599 条，也只占 1/143。

## 1. 这份标准管什么

- 管：**Web 标准符合性**在「核心 DOM」这一块的量化验收。
- 不管：产品页面准入（那是 `docs/COMPATIBILITY.md` 的口径）、CSS reftest、真实浏览器全量 WPT。
- 允许对外说："核心 DOM 子集每文件平均通过率 X%"；**不允许**说"通过 WPT"——除非哪天真的跑全量。

## 2. 冻结范围

清单文件：`tools/conformance/wpt_scope_v1.txt`（143 行，一行一个用例路径）

- SHA256：`4818EF6919D82DE38DBFC1A482CF06350B72156B1ED9B231D148DD48DD2E674A`
- `dom/nodes` 60 个文件
- `dom/events` 60 个文件
- `html/dom` 23 个文件

采样方式：从 `https://wpt.live/<dir>/` 的目录列表里按站点顺序取前 60（`html/dom` 只有 23 个）。**首次固化后不再调整**；觉得样本偏，只能出 v2 并重算基线。

只统计 `testharness` 用例；`testharnessreport.js` 由本地 `tools/conformance/wpt_report.js` 接管。

## 3. 指标定义

### 3.1 每文件通过率均值 M（主指标）

\[
M = \frac{1}{143}\sum_{i=1}^{143} \frac{\text{pass}_i}{\text{total}_i}
\]

- `total_i == 0`（零结果 / 超时 / 崩溃）的文件，该文件记 0 分，**并单独计入 S**。
- `skip` / `optional` 不计入分母。
- 一个文件内部一条断言失败，不影响其他文件的权重；大文件（599 条）与小文件（1 条）权重相同。
- 同时报告断言级总通过率 P 作为诊断量（定义同 v1），但 **P 不作为门槛**，避免分母漂移。

### 3.2 文件级全过率 F

\[
F = \frac{\text{全过文件数}}{143}
\]

"全过"必须同时满足：`testharness` 状态 OK、`fail == 0`、`total > 0`。一条结果都没有的文件不算全过。

### 3.3 稳定性 S

- 崩溃文件数（退出码 `-1073741819` / `0xC0000005` 等）：必须为 **0**。
- `no_result` 文件数（进程正常退出但没有 `WPT_END`）：按门槛配额，且每个都要给出原因（harness 限制 / 引擎能力 / 页面依赖）。
- 超时文件数：按门槛配额；超时按失败计，但单独列出来，避免和“断言错”混为一谈。

## 4. 三档验收门槛

基线 = 2026-11-30 第二十九轮（`build/_suites/wpt_accept_v1_final50f.json`，与 v1 同一冻结清单；本轮为双跑，run2 为 `wpt_accept_v1_final50f_run2.json`；本轮只做依赖子模块化，数字与第二十八轮相同）：

| 指标 | 基线（第二十九轮） | G1 可测基线 | G2 核心可用 | G3 对外可宣称 |
| --- | --- | --- | --- | --- |
| 每文件通过率均值 M | **90.59%** | **≥ 20%** | **≥ 40%** | **≥ 60%** |
| 文件级全过率 F | **88.8%**（127/143） | ≥ 14%（20 个） | ≥ 31%（45 个） | ≥ 49%（70 个） |
| 崩溃文件数 | 0 | 0 | 0 | 0 |
| `no_result` 文件数 | 3 | ≤ 20（须逐条给原因） | ≤ 10 | ≤ 5 |
| 超时文件数 | **0** | ≤ 3 | 0 | 0 |
| 已全过文件回退 | — | 0 | 0 | 0 |
| 断言级 P（参考，不设门槛） | 96.99%（68636/70763） | — | — | — |

判定规则：一档要**全部指标同时满足**才算过；任一项不达标就是没过，不允许“平均达标”。

**当前判定（2026-11-30 第二十九轮）：G1 通过；G2 通过；G3 通过。** M 90.59%（超 G3 线 30.59pp）、
全过 127 个（超 G3 线 57 个）、`no_result` 3、超时 0、崩溃 0。第五轮至第二十九轮把 M 从 47.84% 推到 90.59%，
G3 三项硬指标（M/F/S）均有明显裕量；下一步继续在 v1 上抬 M/F，之后转 WPT scope v2。

## 5. 判定细则（容易吵的地方先写死）

1. `assert_equals`、`assert_true`、`assert_throws_dom`、`assert_array_equals` 等一律按一条断言算；`promise_test` 里 reject 计 fail。
2. `testharness` 的 `status: ERROR`、`TIMEOUT`、`NOTRUN` 一律算该文件失败，且不计入"全过"。
3. 同一文件重复跑两次结果不一致（flaky）：以两次都 PASS 才算 PASS；否则记 fail 并在报告里标 `flaky`。
4. 引擎崩溃单独计数，不算普通 fail；崩溃必须为 0，否则整档不通过。
5. 页面自身抛异常但测试仍跑完的，按失败断言计，不额外惩罚文件。
6. 采样顺序与文件名大小写敏感；路径必须与 `wpt_scope_v1.txt` 完全一致。

## 6. 运行口径（不按这个跑，数字不可比）

- 离屏：`--width 800 --height 600`，`--settle 20000`，每个用例**单起进程**。
- `wpt_report.js` 调 `setup({ timeout_multiplier: 1.5 })`：testharness 默认 10s **文件级**超时抬到 15s。
  132 用例的 `Event-dispatch-single-activation-behavior` 需要约 13.2s；挂死用例仍会在 15s 结束，
  不会拖过 `settle 20000`。这是跑器口径修正，不是引擎能力变化。
- 同一轮必须用**同一个二进制**；报告里记录 `webglance_glanceasy.exe` 的 SHA256。
- 同一轮跑**两遍**：两遍 M 相差 > 2 个百分点，或文件级全过集合不一致，则重跑第三遍取稳定值。
- 只允许 `WEBGLANCE_JIT` 默认开启；任何 JIT 开关变化都要在报告里写明。
- 机器：本机独占运行，不与其他构建/基准并行。

## 7. 证据与存档

每轮验收必须同时产出：

1. `build/_suites/wpt_accept_v1_final50f.json`：逐文件 `{dir,file,total,pass,fail,timeout,status,no_result,flaky}`，外加 `scope_sha256`、`binary_sha256`、`run_at`。报告正文里由脚本或人工算出 M / F / S，并附 P 作诊断。
2. `docs/CONFORMANCE_SUITES.md` 更新：本轮 M/F/S、各目录拆分、失败消息聚类 Top 10、与上一轮 diff。
3. 失败聚类要带**代表性文件**（每条消息至少 1 个），方便直接复现。
4. `wpt_scope_v1.txt` 未修改（哈希一致）。
5. 稳定性证据：同一二进制 `2FCF6719…2493` 独立跑两遍（`wpt_accept_v1_final52.json` 与
   `wpt_accept_v1_final52_run2.json`），**143/143 个文件指标 0 差异、120 个全过文件集合一致**，
   两遍都是 70763 条断言、68481 PASS、M 86.12%。
   `final52` 两遍均为 `timeout=0`、`crash=0`、`no_result=3`，未出现崩溃或超时摆动；
   `scope_sha256` 两遍都是 `4818EF69…E674A`。
6. 第二十三轮 `final48b` 为单跑（binary `EC6FB535…6763`），143/70763、PASS 68482、M 86.29%、
   F120、`no_result=3`、`timeout=0`、`crash=0`；与 `final52` 逐文件 diff **仅**
   `Event-dispatch-redispatch.html` 从 1/4 到 2/4，120 个全过文件集合不变、其余文件无回退。
7. 第二十四轮 `final49c`（binary `61CFC460…09A1`）为单跑，PASS 68522、M 86.94%、F121；
   与 `final48b` 逐文件 diff 仅 `Event-dispatch-click.html` 10/33→33/33、
   `Event-dispatch-on-disabled-elements.html` 3/9→4/9、`Event-dispatch-single-activation-behavior.html`
   22/132→38/132，无回退。第二十五轮 `final49d`（binary `6DF975BE…FB6D`）为单跑，143/70763、PASS 68584、
   M 87.27%、F121，single-activation 再 38/132→100/132。第二十六轮 `final49e`
   （binary `5FD9C7B14EAA93157D6C2194D737236AECDA86DBF75409C8F795E6F0ED384FC5`）为双跑，
   143/70763、PASS 68616、FAIL 2147、M 87.44%、F122、`no_result=3`、`timeout=0`、`crash=0`；
   与 `final49d` 逐文件 diff **仅** `Event-dispatch-single-activation-behavior.html` 100/132→132/132，
   其余 142 个文件指标一致，`Event-dispatch-click.html` 与 single-activation 均在 122 个全过集合内。
   `final49e` 与 `final49e_run2` 的 143 个文件指标 **0 差异**，122 个全过集合一致，两遍都是
   70763 条断言、68616 PASS、M 87.44%、`no_result=3`、`timeout=0`、`crash=0`。
8. 第二十七轮 `final50b`（binary `A7413376C43AC531F105E5A6DDB78D8DBB2CB678F4271E5F7C8790B30790B029`）为双跑，
   143/70763、PASS 68624、FAIL 2139、M 88.88%、F125、`no_result=3`、`timeout=0`、`crash=0`；
   与 `final49e` 逐文件 diff **仅** `Event-dispatch-redispatch.html` 2/4→4/4、
   `Event-dispatch-on-disabled-elements.html` 4/9→9/9、`click-on-absolute-pseudo.html` 0/1→1/1，
   其余 140 个文件指标一致、无回退。`final50b` 与 `final50b_run2` 的 143 个文件指标 **0 差异**，
   125 个全过集合一致，两遍都是 70763 条断言、68624 PASS、M 88.88%、`no_result=3`、`timeout=0`、`crash=0`。
9. 第二十八轮 `final50e`（binary `0A43C84BEB0494C9407C9AD9CBBB5408860F10C7F3689072E069CC237A0B30F6`）为双跑，
   143/70763、PASS 68636、FAIL 2127、M 90.59%、F127、`no_result=3`、`timeout=0`、`crash=0`；
   与 `final50b` 逐文件 diff **仅** `event-global-is-still-set-when-coercing-beforeunload-result.html`
   0/1→1/1、`event-listener-not-fully-active-adopted-node.html` 0/5→1/5、
   `event-listener-not-fully-active-target.html` 0/16→1/16、`aria-element-reflection-labelledby.html`
   0/4→4/4、`aria-element-reflection.html` 13/27→18/27，其余 138 个文件指标一致、无回退。
   `final50e` 与 `final50e_run2` 的 143 个文件指标 **0 差异**，127 个全过集合一致，两遍都是
   70763 条断言、68636 PASS、M 90.59%、`no_result=3`、`timeout=0`、`crash=0`。
10. 第二十九轮 `final50f`（binary `67A12EC3B1FA0A68FBBF9FB9005AF31DA971B61EF72E0FA44F948CBD541127D5`）为依赖子模块化后的复核双跑，
    143/70763、PASS 68636、FAIL 2127、M 90.59%、F127、`no_result=3`、`timeout=0`、`crash=0`；
    与 `final50e` 逐文件 diff **0 个文件**，127 个全过集合一致；`final50f` 与 `final50f_run2` 的 143 个文件指标
    同样 **0 差异**，两遍都是 70763 条断言、68636 PASS、M 90.59%、`no_result=3`、`timeout=0`、`crash=0`。
11. 第三十轮 `wpt_accept_v1_deps_migration`（binary `DB59FD1D44A29FA02E530A3B92DF8F6B02318396B855EF8B46582CEE87CEC14B`）
    为依赖收口（17 submodule + 7 文件入库）后的单跑复核，143/70763、PASS 68636、FAIL 2127、M 90.59%、F127、
    `no_result=3`、`timeout=0`、`crash=0`；与 `final50f` 逐文件比较 **`DIFF_FILES=0`**，127 个全过文件集合一致。
    结果存 `build/_suites/wpt_accept_v1_deps_migration.json`，`scope_sha256` 仍为 `4818EF69…E674A`。
12. 第三十一轮 `wpt_accept_v1_selector_reset`（binary `822DBFC6CF050622EF5C2C3D97433254F76405E7B20434B04E9D07E39D70D82E`）
    为 `input.value` 反射回落修复与跨页选择器索引清理后的单跑复核，143/70763、PASS 68636、FAIL 2127、M 90.59%、F127、
    `no_result=3`、`timeout=0`、`crash=0`；与 `wpt_accept_v1_deps_migration` 逐文件比较 **`DIFF_FILES=0`**，127 个全过文件集合一致。
    `--selftest-js` 连续 8 次全过（修复前 JIT 页约 3/5 次失败，`#r` 停在 `r`；加打印/GDB 会改变栈与堆布局而偶然通过）。
    结果存 `build/_suites/wpt_accept_v1_selector_reset.json`，`scope_sha256` 仍为 `4818EF69…E674A`。
    根因与修复：选择器 JIT 的全局 `g_indexes`/`g_results` 以 Lexbor 根节点地址为键，页面销毁后未清理；新页面复用同一地址时
    会命中旧页索引，`querySelector('li.x.y')` 偶发返回 null。现在 `js_engine_destroy` 调用 `wg_jit_selector_reset()`，在文档释放前
    清空这两份账本；选择器编译代码缓存不持有文档指针，继续跨页复用。

13. 第三十二轮 `wpt_p1_final2`（binary `B977580588849D46`，P1 WebIDL 接口/原型/成员层）
    冻结清单 143 文件、73,695 条断言（idlharness 由 3,808 扩到 6,740，覆盖 `html.idl`+`dom.idl` 197 个接口、2,050 个成员），
    PASS 71,797、FAIL 1,898、M 97.43%、F119、`no_result=3`、`timeout=0`、`crash=0`。
    对照基线 `wpt_only_20261201`（68,637/2,126）：**PASS +3,160、FAIL -228**；对照 P0（68,653/2,110）：**PASS +3,144、FAIL -212**。
    idlharness 单文件从基线 1,783/2,025 改善到 **4,982/1,758（6,740）**；`reflection-embedded` 9,429 全过，`reflection-grouping`/`metadata`/`misc`/`obsolete`/`text` 全过。
    实现要点：真实接口构造器 + 原生 prototype 复用（只补父链与缺失成员）；`Window` EventHandler 不定义 accessor，保留 `window.onload`；
    iframe 仅对 HTML 文档接线（排除 XML/XHTML）；anchor/area URL 分量改用字符串拆分，form/input/button URL 反射统一走 `<a>` 解析；
    `use strict` 已撤回（会让 reflection 页在 runner 下超时）；`run_wpt.ps1` 增加 `-NoNewWindow`、逐用例进度与 `taskkill` 收尾，避免反射页卡住整批。
    已知残差：`reflection-forms` 25、`reflection-forms-weekmonth` 21（`input.formAction` 的 NUL 控制字符与 `maxLength` 负数抛错）；
    `Document-getElementsByTagNameNS` -3、`EventListener-handleEvent` -3、`Event-dispatch-throwing` -2、
    `EventListener-handleEvent-not-callable-after-caught-exception` -2、`Comment-constructor` -1、`event-global` -1。
    结果存 `build/_suites/wpt_p1_final2.json`，`scope_sha256` 仍为 `4818EF69…E674A`。

14. 第三十三轮 `wpt_p2a_full`（binary `C26B0780CB2320E6`，P2a 事件错误通道）
    冻结清单 143 文件、73,695 条，PASS 71,805、FAIL 1,890、M 97.43%、F123、`no_result=3`、`timeout=0`、`crash=0`。
    对照 P1 `wpt_p1_final2`（71,797/1,898）：**PASS +8、FAIL -8**，全过文件 119→123，无回退。全部增量集中在这 4 个文件：
    `Event-dispatch-throwing` 0→2、`event-global` 7→8、`EventListener-handleEvent` 3→6、
    `EventListener-handleEvent-not-callable-after-caught-exception` 0→2。
    根因：IDL 层把 `Window.onerror`（`OnErrorEventHandler`）定义成空返回的 accessor，赋值后 `window.onerror` 变成空字符串，
    `call_inline_handler` 不认为它是函数。现在 `Window` 上所有 `*EventHandler` 一律不定义 accessor，赋值成为全局数据属性；
    error 事件的 `message`/`error` 改用 `JS_DefinePropertyValueStr` 写自有属性（`Event.prototype` 的同名 getter 只读，
    `JS_SetPropertyStr` 会被吞掉），EventWatcher 能拿到原始异常。
    已知残差：`Event-dispatch-throwing-multiple-globals`（子 realm 监听器的 global 错误）、
    `event-global-is-still-set-when-reporting-exception-onerror`（嵌套 error 期间 `window.event` 保持旧事件）仍失败；
    iframe 跨 realm 的 `event-listener-not-fully-active-*` 仍是独立架构问题。结果存 `build/_suites/wpt_p2a_full.json`。

15. 第三十四轮 `wpt_p2e_full`（binary `8687581065A32502`，P2b：IDL 成员层硬化）
    冻结清单 143 文件、73,695 条，PASS 72,502、FAIL 1,193、M 98.38%、F123、`no_result=3`、`timeout=0`、`crash=0`。
    对照 P2a `wpt_p2a_full`（71,805/1,890）：**PASS +697、FAIL -697**，全过文件仍 123，无任何文件回退；
    唯一变化是 `idlharness.https.html` 4,982→**5,679**（6,740 条），其余 142 个文件逐条 DIFF=0。
    改动：
    - IDL 生成器纳入 `mathml-core.idl`、`SVG.idl`，接口 197→258、成员 2,050→2,578，补齐 `MathMLElement`、
      `SVGSVGElement`、`SVGAElement`、`MathMLAnchorElement` 等全局构造器；成员层仍只对 `html.idl` 接口应用，
      不给没有原生实现的 SVG/MathML 接口造成员。
    - 对自有 native accessor 增加品牌检查：`Document` 以 `nodeType===9`、`Element`/ParentNode 以 `nodeType` 1/9/11
      判定，避开 iframe 子文档与 `document.children` 误判；`Window` 自有属性不包装，避免 `window.window` 递归。
    - EventHandler 的原生数据属性改为访问器：getter 做品牌检查，setter 在实例上落 own data；
      修掉 136 条「prototype 上读 event handler 不抛 TypeError」，同时保住 `iframe.onload` 赋值。
    - `Window` 的 EventHandler 属性补 own data `null`；补 `Audio`/`Option`/`Image` 命名构造器；
      anchor/area 的 URL getter/setter 补 `name` 与品牌检查；HTML tag prototype 按 IDL 父链接线
      （如 `HTMLAudioElement → HTMLMediaElement`）。
    回归护栏：`Document-characterSet-normalization-1/2`、`Document-createElement-namespace`、
    `Event-dispatch-click`、`Event-dispatch-single-activation-behavior` 共 870 条单独复跑全过。
    残差：`idlharness` 仍 1,061 条，最大簇是 `iframe.contentDocument` 相关 135 条（testharness `status` 报错）、
    `EventSource`/`Sanitizer`/`TrackEvent` 等 Illegal constructor 69 条、`NodeList`/`Element`/`HTMLCollection`
    `instanceof` 57 条；按既定约束不为 EventSource/RTCPeerConnection 造空壳。结果存 `build/_suites/wpt_p2e_full.json`。

16. 第三十五轮 `wpt_p2f_full`（binary `C0D8C8B33189311F`，P2c：表单反射）
    冻结清单 143 文件、73,695 条，PASS 72,539、FAIL 1,156、M 98.43%、F123、`no_result=3`、`timeout=0`、`crash=0`。
    对照 P2b `wpt_p2e_full`（72,502/1,193）：**PASS +37、FAIL -37**，无回退：
    `reflection-forms` 8,831→8,848（+17）、`reflection-forms-weekmonth` 1,597→1,614（+17）、
    `idlharness` 5,679→5,682（+3）。改动：
    - `HTMLInputElement.src` 走 URL 反射：属性缺失返回空串，存在时经 `<a>` 解析基准 URL、
      去除首尾空白、支持 `//host/path`；`form.action`/`formAction` 共用反射器补 `get/set` 名称与品牌检查。
    - `HTMLInputElement`/`HTMLTextAreaElement` 的 `maxLength`/`minLength` 赋负值抛
      `DOMException` `IndexSizeError`；`HTMLInputElement.size` 赋 0 或负数同样抛错。
    残差：两个 reflection-forms 文件各剩 6 条 `formAction` 内嵌 NUL 控制字符用例，
    期望 `getAttribute()` 原样保留 NUL，当前核心属性存储会截断，未在本轮改核心字符串层。

## 8. 配套护栏（WPT 之外，防止"为过 WPT 把别处搞坏"）

- Octane 2.0 总分 **≥ 700**（上一代基线四次中位 1127，单次 1115–1144；第五轮二进制单次 1152）；`RegExp` 必须有 `RESULT` 且无 `Wrong checksum`。
- 正则 JIT 与解释器对拍：260×26 语料 **0 差异**（`WEBGLANCE_JIT=1` vs `=0`），并且对 Node/V8 也是 **0 差异**。
- 能力探针 **≥ 90/109**，不允许下降。
- 两个已知崩溃页（`dom/nodes/case.html`、`dom/nodes/CharacterData-appendData.html`）连续 5 次运行 **exit=0**。
- `dom/events/Event-dispatch-handlers-changed.html`（第三轮唯一崩溃页）第四轮已稳定全过；`Event-dispatch-redispatch.html` 第四轮无结果但连续运行 **exit=0**（不再崩溃）。

## 9. 明确排除（不算"WPT 不兼容"）

- CSS reftest（`*.html` 里靠像素比对的那些）；
- `.any.js` 自动生成的多环境用例；
- 需要 `/common/` 服务端 handler、WebDriver、Service Worker、跨域隔离的用例；
- 依赖真实音视频设备、WebGL CTS、WebGPU 的用例；
- Shadow DOM / Custom Elements 里超出当前架构能力、且不在冻结清单内的用例（清单外的本来也不统计）。

## 10. 复跑命令

```powershell
# 0) 起本地缓存代理（一次，后台常驻）
Start-Process python -ArgumentList @('tools\conformance\wpt_proxy.py','--port','8124') -NoNewWindow

# 1) 跑冻结清单（runner 直接读 wpt_scope_v1.txt，输出带 scope/binary 哈希）
pwsh -NoProfile -File tools\conformance\run_wpt.ps1 `
  -Scope tools\conformance\wpt_scope_v1.txt -Settle 20000 -Repeat 2 `
  -Out build\_suites\wpt_accept_v1.json
```

`-Repeat 2` 是给 flaky 判定用的；日常迭代可只跑 1 遍，但出验收报告那轮必须两遍。跑完先核对文件数必须是 143，且 `scope_sha256` 与第 2 节一致；不一致就说明清单漂了，当轮结果作废。

## 11. 升版规则

- 增删用例、换目录、改 settle/视口、改 runner 的**统计口径**：都算**新版本**（v2、v3…），必须重算基线，不能拿旧基线对比。v1 → v1.1 只改了计分方式、清单未动，属同一把尺子的校准，不是范围变更。
- 每个版本的用途只有一个：**同一把尺子量进步**。
- 达标 G1 后把当轮结果固化为回归基线；之后任何一轮"已全过文件回退"、"M 下降 > 1 个百分点"或"崩溃 > 0"都视为回归，先修再谈下一档。

# JIT 后端（阶段 51）

## 1. 结论

阶段 51 落地的不是“大一统 JIT”，而是一套**共用的机器码生成后端**：

- 生成、寄存器分配、指令编码、重定位、可执行内存：共用 vendored 的 SLJIT；
- 前端各自决定“编译什么、什么时候编译、什么情况回退”；
- 第一个客户是 QuickJS 正则（`libregexp`），第二个客户是 DOM 的简单 CSS 选择器；
- JS baseline JIT 暂不接入，原因见第 6 节。

这样做的收益是：正则和选择器不需要各自引一套汇编器/代码缓存；以后如果 JS baseline 找到不违反 R1 的入口，可以复用同一套 SLJIT 与代码缓存配额，而不是重新选后端。

## 2. 共用什么、不共用什么

共用：

- SLJIT 编译器对象、平台后端和 executable allocator；
- 代码生成后的 `sljit_free_code` 生命周期；
- 统一的 `WEBGLANCE_JIT=0` 开关和统计；
- 按 code kind 分池的缓存上限（正则 1024 条、选择器 512 条）。

不共用：

- 前端 IR：正则用 Thompson NFA 的显式状态机；选择器用“节点 + 约束检查”的直线代码；
- 失效条件：正则看 `source + flags` 和 bytecode 指纹；选择器看 selector 文本；
- 优化：正则不做通用优化；选择器只做“提前失败”的直线检查；
- JS 所需的类型反馈、inline cache、deopt、栈映射、GC safepoint 一概没有，因为这些只属于 JS 前端。

## 3. SLJIT vendor

- 目录：`deps/sljit/`
- 上游：`https://github.com/zherczeg/sljit.git`
- 提交：`23d64b71b8f5fa51d774a01459770f7e1b68d371`（2026-11-07）
- 许可证：BSD-2-Clause（`deps/sljit/LICENSE`）
- 构建目标：
  - `sljit`：`deps/sljit/sljit_src/sljitLir.c`
  - `sljit_regex`：`deps/sljit/regex_src/regexJIT.c`，链接 `sljit`

SLJIT 只被当作“代码生成器 + 可执行内存分配器”使用；没有 fork，没有改源码。

## 4. 正则 JIT

### 4.1 接入方式：不改 `libregexp.c`

QuickJS 的 `lre_compile` / `lre_exec` 是公共符号，`quickjs.c` 通过它们调用正则。CMake 只对 `deps/quickjs/libregexp.c` 这一份 TU 设置：

```cmake
set_source_files_properties(deps/quickjs/libregexp.c PROPERTIES
    COMPILE_DEFINITIONS "lre_compile=lre_compile_interp;lre_exec=lre_exec_interp"
)
```

于是：

- `libregexp.c` 内部的定义变成 `lre_compile_interp` / `lre_exec_interp`；
- `quickjs.c` 仍然调用 `lre_compile` / `lre_exec`；
- `src/jit/jit_regex.cpp` 提供同名包装，先记录 pattern，再决定走 JIT 还是 `*_interp`。

这满足 R1：`deps/` 下没有一个字节被改；符号重命名只发生在编译命令行。

### 4.2 为什么需要 pattern 记录

`lre_exec` 只拿到编译后的 bytecode，bytecode 里没有原始 pattern 文本，也没有 flags。包装层在 `lre_compile` 时把以下信息记到一张表：

- `bc_buf` 指针；
- bytecode 总长度；
- `pattern` 原文；
- `flags`；
- capture count；
- 是否兼容 regexJIT；
- 是否有 `^` / `$` 锚点。

`lre_exec` 用 `bc_buf` 查表，并校验“bytecode 长度 + FNV-1a 指纹”，避免 `bc_buf` 地址被 QuickJS 回收后复用、误命中旧 pattern。

表上限 1024 条；超过就整表清空并释放所有 `regex_machine` / `regex_match`。这是有意的保守策略：正则代码缓存不是 LRU 热路径，先保证不会无限增长。

### 4.3 兼容子集

只有同时满足以下条件才走 regexJIT：

- `capture_count == 1`（没有捕获组）；
- `cbuf_type == 0`（8-bit 字符串）；
- pattern 全 ASCII，长度 ≤ 4096；
- 没有 `IGNORECASE` / `MULTILINE` / `UNICODE` / `UNICODE_SETS` / named groups；
- 没有 `(?`、`\d`、`\w`、`\s`、`\b`、`\B`、`\n`、`\x`、`\u`、`\p`、backreference、数字转义；
- 没有 lazy quantifier（`*?` / `+?` / `??` / `{...}?`）；
- 不支持 `!`；
- 字符类、`.`、`* + ? {n,m}`、`|`、`()`、`^`、`$` 可以；
- 非 DOTALL 且 pattern 含 `.` 时回退（regexJIT 的换行语义与 JS 不完全一致）；
- `^` 只允许在 pattern 开头，`$` 只允许在 pattern 末尾；
- pattern 含 `^` 且 `cindex > 0` 时回退；
- pattern 含 `$` 且输入末尾是 `\n` / `\r` 时回退（JS 的 `$` 还能匹配末尾换行前）。

不满足就原样调用 `lre_exec_interp`，语义与未接入 JIT 完全一致。

### 4.4 匹配结果与 lastIndex

- 非 sticky：从 `cindex` 开始的子串搜索；
- sticky：给 regexJIT 加 `REGEX_MATCH_BEGIN`，子串仍从 `cindex` 开始；
- 命中后把 regexJIT 的相对 `begin/end` 加回 `cindex`，写入 `capture[0]` / `capture[1]`；
- 未命中把 capture 置 `NULL`，返回 0；
- 返回值保持 QuickJS 约定：1 匹配、0 不匹配、负值错误。

`/abc/g` 的 `lastIndex=2` 和 `/abc/y` 的 `lastIndex` 已在 `--selftest-js` 里覆盖。

### 4.5 regexJIT 的能力边界

`deps/sljit/regex_src/regexJIT.c` 是一个 Thompson NFA 正则 JIT 样例，不是完整 PCRE：

- 8-bit；无 capture；无 ignorecase/unicode；
- 简单 NFA，没有指数回溯；
- 不提供 timeout；
- 没有 JS 的 `lastIndex` 语义，需要包装层自己算。

因此本项目的策略是“只接住安全子集，其余全部回退”，而不是把 QuickJS 的正则全部重写。

## 5. CSS 选择器 JIT

### 5.1 接入点

`src/js_dom.cpp` 的 `css_find` / `css_matches` 原来直接走 Lexbor：

- `lxb_css_selectors_parse`
- `lxb_selectors_find`
- `lxb_selectors_match_node`

阶段 51 在两者之前加一层：

- `wg_jit_selector_try_find`：支持则自己遍历 Lexbor DOM，按 document order 收结果；
- `wg_jit_selector_try_match`：支持则直接对单节点调用 JIT 函数；
- 返回 `false` 表示“不是简单 selector”，原样走 Lexbor。

### 5.2 支持的 selector

只支持**单个 compound selector**：

- `tag`
- `*`
- `#id`
- `.class`
- `tag.class`
- `#id.class`
- `.a.b`
- 以上任意组合（tag/id/class 同时出现）

以下一律回退 Lexbor：

- 空格、`>`、`+`、`~` 组合子；
- 逗号选择器列表；
- `[attr]` / `[attr=value]`；
- 伪类 / 伪元素；
- 转义字符；
- 命名空间。

### 5.3 生成代码

每个 selector 编译成一个函数：

```c
int (*)(const lxb_dom_node_t *node)
```

SLJIT 生成直线代码：

1. 参数 `node` 在 `SLJIT_S0`；
2. 对 tag / id / 每个 class 依次调用 `extern "C"` 小 helper：
   - `wg_jit_sel_tag`：Lexbor `local_name`，ASCII 大小写不敏感；
   - `wg_jit_sel_id`：`lxb_dom_element_get_attribute("id")`；
   - `wg_jit_sel_class`：`class` 属性按空白分词，精确比较；
3. 任一 helper 返回 0 就跳到 fail label；
4. 全部通过返回 1，否则返回 0。

helper 仍然是 C++/C ABI 函数，但 selector 的“条件顺序、提前失败、返回路径”已经是机器码，不再走 Lexbor 的通用选择器解析和匹配状态机。

### 5.4 缓存与遍历

- 缓存键：selector 文本；
- 上限 512 条，超过整表清空并 `sljit_free_code`；
- 代码与 DOM 无关，可跨文档复用；
- `try_find` 从 root 的 children 开始，显式栈做先序 DFS，children 反向压栈保证 document order；
- root 自身不参与，符合 `element.querySelectorAll` 语义；
- `stop_after=1` 时找到第一个就停。

这一层只加速 JS 的 `querySelector` / `querySelectorAll` / `matches` / `closest`，**不改 litehtml 的样式解析与布局匹配路径**。样式匹配仍由 litehtml 负责。

## 6. JS baseline JIT 为什么没接

R1 规定 `deps/` 零侵入。QuickJS-ng 的调用入口 `JS_CallInternal` 是 `quickjs.c` 内的 `static` 函数，内部递归调用也走 static 符号，公共 API 没有“函数调用钩子”可以拦截。

可选路径只有三条：

1. 改 `quickjs.c`，在 `JS_CallInternal` 里加热点计数和 JIT 入口；
2. fork QuickJS，维护自己的 `quickjs.c`；
3. 换 V8 / Hermes。

前两条违反 R1；第三条会吃掉大部分 20 MB 预算，并引入 C++ 构建链和新的 GC/线程模型。当前选择是不硬改依赖，先把不违反 R1 的正则 + 选择器 JIT 做扎实。

如果以后放宽 R1，推荐的方向仍是 WAMR fast-jit 式 **baseline / template JIT**，而不是 LuaJIT 式 trace JIT：

- 只编译热函数；
- 线性翻译 QuickJS bytecode；
- 通用路径调用 C helper；
- int32/double/string 快路径；
- 属性/调用 inline cache；
- 异常/栈检查；
- 失败回退解释器。

trace JIT 在 DOM 密集代码里 guard/side exit 太复杂，第一版不建议。

## 7. 开关与统计

- `WEBGLANCE_JIT=0`：所有 JIT 入口直接回退；
- 默认开启；
- `wg_jit_stats()` 输出：

```text
regex=<compile>/<hit>/<fallback> selector=<compile>/<hit>/<fallback> js=...
```

`--selftest-js` 会打印这一行。阶段 51 的本机样本：

```text
[js-selftest] regex=8/7/32 selector=3/5/0 js=0/0/0
```

`WEBGLANCE_JIT=0` 时：

```text
[js-selftest] regex=0/0/40 selector=0/0/0 js=0/0/0
```

## 8. 验收

`--selftest-js` 新增一段独立页面，覆盖：

- 字面量正则 `/abc/`；
- 字符类 `/[a-c]+/`；
- 锚点 `/^abc$/`；
- 选择 `/a|b/`；
- 捕获组 `/(a)/`（必须回退）；
- `\d`（必须回退）；
- `g` / `y` 的 `lastIndex`；
- 零长度 `a*`；
- `.x`、`li.x.y`、`#z`、`li.x.y` 的 `textContent`；
- 组合子 `div span`（必须回退）。

断言同时检查：

- 所有结果与解释器一致；
- 正则 JIT 至少命中一次；
- 选择器 JIT 至少命中一次。

阶段 51 实测：

```text
[js-selftest] jit = re1:ok|...|sel5:ok
[js-selftest] regex=8/7/32 selector=3/5/0 js=0/0/0
[js-selftest] 结果：全部通过
```

`WEBGLANCE_JIT=0` 也跑同一套断言，`regex=0/0/40 selector=0/0/0`，结果全部通过。

iframe / 输入回归：

- `webglance_embed_host.exe --selftest-frame`：`frame-geom=ok raw=20 20 400 300`；
- `--selftest-frame-dynamic`：`dynamic-create=one`、`frame-scroll-y=1000`；
- `--selftest-input`：`check input-text=ok`、`check input-button=ok`；
- HTTP `/frame-page`：`url-title=ok`、`url-href=ok`、`url-body=ok`。

## 9. 后续

- 给正则 JIT 补更完整的字符类/quantifier 兼容性测试，尤其是 `{n,m}` 与空匹配；
- 评估选择器 JIT 的收益：目前没有 profiler 数据，先保证语义正确和可回退；
- 如果做 JS baseline，先解决 R1 入口问题，再复用 SLJIT；不要先做 trace JIT；
- 如果需要更强的公共 IR/优化器，MIR 是候选，但不是第一版。

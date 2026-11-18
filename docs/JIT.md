# JIT 后端（阶段 52）

## 1. 结论

阶段 51 建立了共用 SLJIT 后端，先接正则和 CSS 选择器；阶段 52 放宽 R1，在 vendored QuickJS 上做**唯一一个单点钩子**，让 JS baseline JIT 真正接进 `JS_CallInternal`。

当前形态：

- 生成、寄存器分配、指令编码、重定位、可执行内存：共用 vendored 的 SLJIT；
- 三个前端：QuickJS 正则、DOM 简单选择器、QuickJS JS 字节码；
- JS 前端是 **baseline / template JIT**：线性翻译热函数字节码，通用路径调 C helper，数值/局部变量/跳转做机器码内联；
- JS JIT **默认关闭**，`WEBGLANCE_JIT_JS=1` 显式开启。原因是当前版本在纯数值长循环上仍慢于 QuickJS 解释器，详见第 8 节；
- 正则与选择器 JIT 仍默认开启，`WEBGLANCE_JIT=0` 可一键关掉全部 JIT。

## 2. 共用什么、不共用什么

共用：

- SLJIT 编译器对象、平台后端和 executable allocator；
- `sljit_free_code` 生命周期；
- 统一的 `WEBGLANCE_JIT` 开关和 `wg_jit_stats()` 统计；
- 按 code kind 分池的缓存上限（正则 1024、选择器 512、JS 64）。

不共用：

- 前端 IR：正则用 Thompson NFA，选择器用“节点 + 约束检查”的直线代码，JS 用 QuickJS bytecode；
- 失效条件：正则看 `source + flags + bytecode 指纹`，选择器看 selector 文本，JS 看 bytecode 指针 + 字节副本；
- JS 的类型反馈、inline cache、deopt、栈映射、GC safepoint 一概没有；这是 baseline 模板，不是优化 JIT。

## 3. SLJIT vendor

- 目录：`deps/sljit/`
- 上游：`https://github.com/zherczeg/sljit.git`
- 提交：`23d64b71b8f5fa51d774a01459770f7e1b68d371`
- 许可证：BSD-2-Clause（`deps/sljit/LICENSE`）
- 构建目标：`sljit`、`sljit_regex`

SLJIT 只被当作“代码生成器 + 可执行内存分配器”使用；没有改 SLJIT 源码。

## 4. 正则 JIT

### 4.1 接入方式：不改 `libregexp.c`

QuickJS 的 `lre_compile` / `lre_exec` 是公共符号。CMake 只对 `deps/quickjs/libregexp.c` 这一份 TU 做符号重命名：

```cmake
set_source_files_properties(deps/quickjs/libregexp.c PROPERTIES
    COMPILE_DEFINITIONS "lre_compile=lre_compile_interp;lre_exec=lre_exec_interp"
)
```

`src/jit/jit_regex.cpp` 提供同名包装：先记录 pattern，再决定走 regexJIT 还是 `*_interp`。

### 4.2 pattern 记录

`lre_exec` 只拿到编译后的 bytecode，bytecode 里没有原始 pattern 文本和 flags。包装层在 `lre_compile` 时记录：

- `bc_buf` 指针、bytecode 总长度、FNV-1a 指纹；
- `pattern`、`flags`、capture count；
- 是否兼容 regexJIT、是否有 `^` / `$` 锚点。

表上限 1024 条，超过整表清空并释放 `regex_machine` / `regex_match`。

### 4.3 兼容子集

只有同时满足以下条件才走 regexJIT：

- `capture_count == 1`（没有捕获组）；
- `cbuf_type == 0`（8-bit 字符串）；
- pattern 全 ASCII，长度 ≤ 4096；
- 没有 `IGNORECASE` / `MULTILINE` / `UNICODE` / `UNICODE_SETS` / named groups；
- 没有 `(?`、`\d`、`\w`、`\s`、`\b`、`\B`、`\n`、`\x`、`\u`、`\p`、backreference、数字转义；
- 没有 lazy quantifier；
- 字符类、`.`、`* + ? {n,m}`、`|`、`()`、`^`、`$` 可以；
- 非 DOTALL 且 pattern 含 `.` 时回退；
- `^` 只允许在 pattern 开头，`$` 只允许在 pattern 末尾；
- `$` 且输入末尾是 `\n` / `\r` 时回退。

不满足就原样调用 `lre_exec_interp`。

## 5. CSS 选择器 JIT

### 5.1 接入点

`src/js_dom.cpp` 的 `css_find` / `css_matches` 在 Lexbor 之前加一层：

- `wg_jit_selector_try_find`：支持则自己遍历 Lexbor DOM，按 document order 收结果；
- `wg_jit_selector_try_match`：支持则直接对单节点调用 JIT 函数；
- 返回 `false` 表示“不是简单 selector”，原样走 Lexbor。

### 5.2 支持范围

只支持单个 compound selector：

- `tag`、`*`、`#id`、`.class`
- `tag.class`、`#id.class`、`.a.b`
- 以上任意组合

以下回退 Lexbor：组合子、逗号列表、属性选择器、伪类/伪元素、转义字符、命名空间。

### 5.3 生成代码

每个 selector 编译成：

```c
int (*)(const lxb_dom_node_t *node)
```

SLJIT 生成直线代码：tag / id / 每个 class 依次调用 `wg_jit_sel_tag` / `wg_jit_sel_id` / `wg_jit_sel_class`，任一失败直接跳 fail label。

### 5.4 缓存与遍历

- 键：selector 文本；上限 512 条；
- 代码与 DOM 无关，可跨文档复用；
- `try_find` 显式栈先序 DFS，children 反向压栈保证 document order；
- `stop_after=1` 时找到第一个就停。

这一层只加速 JS 的 `querySelector` / `querySelectorAll` / `matches` / `closest`，不改 litehtml 的样式解析与布局匹配。

## 6. JS baseline JIT

### 6.1 R1.1 单点钩子

`JS_CallInternal` 是 `quickjs.c` 内的 `static` 函数，公共 API 没有函数调用钩子。阶段 52 在 `deps/quickjs/quickjs.c` 增加一个最小钩子：

- 位置：`JS_CallInternal` 完成 `sf`、`arg_buf`、`var_buf`、`stack_buf`、`sp`、`pc`、`ctx` 初始化之后、`restart:` 之前；
- 只调用一次 `wg_js_jit_try_run(&frame, &ret_val)`；
- 成功：把返回值写入 `ret_val`，`goto done`，复用 QuickJS 原有的 `close_var_refs` 和 `local_buf..sp` 清理；
- 未接管/回退：把 `sp`、`pc` 重置回帧起点，继续解释器。

diff 由 `patch/quickjs-js-jit-hook.patch` 记录，可用 `git apply --reverse` 回退。`deps/quickjs` 仍是无 `.git` 的 vendored 目录，修改由父仓库跟踪。

### 6.2 桥接 ABI

`src/jit/jit_js.h` 只暴露：

```c
struct wg_js_jit_frame {
    void *context;
    const unsigned char *bytecode;
    int bytecode_len;
    const void *cpool;
    int cpool_count;
    void *arg_buf;
    void *var_buf;
    int arg_count;
    int var_count;
    int stack_size;
    int is_constructor;
    int func_kind;
    int var_ref_count;
    int closure_var_count;
};

int wg_js_jit_try_run(const struct wg_js_jit_frame *f, void *out_value);
```

`src/jit` 不包含 `JSFunctionBytecode` 私有布局；布局字段只在 `quickjs.c` 的钩子处填充。

### 6.3 生成代码形态

- SLJIT 模板 / baseline，不是 trace JIT；
- 每个函数编译成一个 `int (*)(JitCtx *)`；
- 机器码负责消除解释器 dispatch 和控制流；
- 每个受支持 opcode 生成一次 C helper 调用，helper 操作 `JSValue` 栈、局部变量和参数；
- 条件跳转由 SLJIT 比较 helper 返回的 truthy 值后直接跳到目标 label；
- `goto` 直接跳；
- 失败回退解释器。

### 6.4 内联快路径

为降低“每个字节码一次 C helper”的开销，`jit_js.cpp` 对常见 opcode 生成机器码内联路径：

- `push_minus1` / `push_0..7` / `push_i8` / `push_i16` / `push_i32`
- `get_loc` / `get_loc8` / `get_loc0..3` / `get_loc0_loc1`
- `put_loc` / `put_loc8` / `put_loc0..3` / `set_loc` / `set_loc0..3`
- `get_arg` / `get_arg0..3` / `put_arg` / `put_arg0..3` / `set_arg` / `set_arg0..3`
- `add` / `sub` / `mul` 的 int32 快路径，溢出或非 int 回退 helper
- `lt` / `lte` / `gt` / `gte` 的 int32 快路径，生成 bool 结果
- `add_loc` / `inc_loc` / `dec_loc` 的 int32 快路径
- `if_true` / `if_false` / 短跳转的 int/bool 真值快路径
- `goto` / 向后条件跳转的 fuel 内联递减

快路径只处理非引用计数 tag；遇到引用值、非 int、溢出、栈容量不足时跳回 helper 或 bail。

`SLJIT_S1` 保存 `stack_data`，`SLJIT_S2` 保存当前栈顶指针；helper 调用前后 `sync_sp` / `reload_sp`，避免每条字节码重复“load sp / shift / load base”。

### 6.5 受支持子集

数值、局部变量、参数、常量、循环：

- `push_minus1` / `push_0..7` / `push_i8/i16/i32`
- `push_const` / `push_const8`
- `push_true/false` / `undefined/null`
- `get_loc/put_loc/set_loc`、短 local opcode、`get_loc0_loc1`
- `get_arg/put_arg/set_arg`、短 arg opcode
- `drop/dup/swap/nip/nip1`
- `add/sub/mul/div/mod/pow`
- `and/or/xor/shl/sar/shr`
- `neg/inc/dec`
- `inc_loc/dec_loc/add_loc`
- `lt/lte/gt/gte/eq/neq/strict_eq/strict_neq`
- `if_true/if_false` 及短跳转
- `goto/goto8/goto16`
- `return/return_undef`
- `nop`

### 6.6 拒绝的函数

任何对象/属性/数组/闭包/`var_ref`/`call`/`throw`/`catch`/`gosub`/`with`/`this`/`typeof`/`instanceof`/`in`/`new`/`delete`/`for_in`/`for_of`/`iterator`/`generator`/`async` 相关 opcode，整个函数不编译，永久回退解释器。

入口直接拒绝：`func_kind != 0`、构造器调用、`var_ref_count != 0`、`closure_var_count != 0`。

### 6.7 缓存与热度

- 外部缓存最多 64 个函数；
- 每个函数前 2 次调用走解释器，第 3 次达到阈值后编译并执行；
- 编译失败或运行时回退达到 2 次后标记 `failed`，不再尝试；
- 缓存 key 用 `byte_code_buf` 指针，但 entry 保存 bytecode 字节副本；每次命中先比长度，再 `memcmp` 校验，避免 QuickJS 回收后同一地址复用导致旧机器码误命中；
- 命中不匹配则替换 entry；
- 代码释放走 `sljit_free_code`。

### 6.8 回退与恢复

`JitCtx` 构造时 `JS_DupValue` 快照 `arg_buf` / `var_buf`。运行时 bail：

1. 释放 JIT 栈；
2. 释放当前 arg / var；
3. 把快照搬回；
4. 返回 0，解释器从帧起点重跑。

成功返回：

1. 释放快照和剩余 JIT 栈；
2. 栈顶结果转移给 `out`；
3. 不重复释放 `ret_val`。

### 6.9 燃料保护

`JitCtx.fuel` 当前为 `2000000`。`goto` 或向后条件跳转前递减，耗尽即 bail 回解释器。燃料递减已内联进机器码，不再每轮调用 helper。

## 7. 开关与统计

- `WEBGLANCE_JIT=0`：所有 JIT 入口直接回退；
- `WEBGLANCE_JIT_JS=1`：显式开启 JS baseline JIT；
- JS JIT 默认关闭；正则和选择器 JIT 默认开启；
- `--selftest-js` 会在进程内设置 `WEBGLANCE_JIT_JS=1`，确保自检覆盖 JS JIT；
- `wg_jit_stats()` 输出：

```text
regex=<compile>/<hit>/<fallback> selector=<compile>/<hit>/<fallback> js=<compile>/<hit>/<fallback>
```

阶段 52 本机样本（`--selftest-js`）：

```text
[js-selftest] regex=8/7/32 selector=3/5/0 js=6/355/62
```

`WEBGLANCE_JIT=0` 时：

```text
[js-selftest] regex=0/0/40 selector=0/0/0 js=0/0/0
```

## 8. 性能现状

同一页 `build/_bench_jit.html`，60 次 `f(100000)`，共 600 万次循环：

- JS JIT 关闭（默认）：`bench-ms=122`；
- `WEBGLANCE_JIT_JS=1`：`bench-ms=318`。

当前 baseline 模板在纯数值长循环上仍慢于 QuickJS 解释器。原因不是单一 helper 调用，而是模板 JIT 仍然围绕 `JSValue` 栈做内存读写、每个 opcode 的边界检查和 helper 调度；在 6M 次短循环里，这些固定开销大于解释器直接线程分发的开销。因此：

- JS JIT 默认关闭，避免真实页面回退；
- 正则/选择器 JIT 不受影响；
- 性能优化列为后续工作，不在本阶段强行打开默认开关。

## 9. 验收

`--selftest-js` 新增：

- `jitLoop`：for 循环 + `add_loc` / `inc_loc`；
- `jitCond`：while + if；
- `jitArith`：参数和局部变量；
- `jitBad`：字符串参数，验证运行时回退；
- `jitCalc`：`% | & ^ << >> **`；
- `jitCmp`：`< <= > >= === !==`。

断言覆盖 `js1..js7` 与 `wg_jit_hit_count(WG_JIT_JS) > 0`。

阶段 52 实测：

```text
[js-selftest] jit = re1:ok|...|sel5:ok|js1:ok|...|js7:ok
[js-selftest] regex=8/7/32 selector=3/5/0 js=6/355/62
[js-selftest] 结果：全部通过
```

`WEBGLANCE_JIT=0` 也跑同一套断言，`regex=0/0/40 selector=0/0/0 js=0/0/0`，全部通过。

iframe / 输入 / HTTP 回归：

- `--selftest-frame`：`frame-geom=ok raw=20 20 400 300`；
- `--selftest-frame-dynamic`：`dynamic-create=one`、`frame-scroll-y=1000`；
- `--selftest-input`：`input-rect=ok`、`check input-text=ok`、`check input-button=ok`；
- HTTP `/frame-page`、`/frame-post-page`、`/frame-srcdoc`：退出码 0。

## 10. 后续

- 给 JS baseline 补对象/属性/调用 inline cache 和真正的寄存器分配，再评估默认开启；
- 评估选择器 JIT 的实际收益；目前没有 profiler 数据，先保证语义正确和可回退；
- 若需要更强的公共 IR/优化器，MIR 是候选，但不是第一版；
- 不改 QuickJS 的 GC/异常模型；JIT 只做“能安全接管的小函数”，其余全回退。

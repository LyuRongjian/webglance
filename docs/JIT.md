# JIT 后端（阶段 56：选择器增量索引 / 正则预过滤 / JS 数值扩展）

## 1. 结论

阶段 51 建立了共用 SLJIT 后端，先接正则和 CSS 选择器；阶段 52 放宽 R1，在 vendored QuickJS 上做**唯一一个单点钩子**，让 JS baseline JIT 真正接进 `JS_CallInternal`。阶段 53 把 JS 前端从“带检查的 bytecode 模板”换成**非装箱数值专用编译器**，P0～P4 的数值路径全部落地。阶段 54 把正则安全子集从“只认字面量/字符类”扩到 ASCII `\d`/`\w`/`\s`、ASCII `i` flag，并加字面量前缀预过滤。阶段 55 把选择器 JIT 从“单 compound”扩成**组合子 + 右到左匹配 + Bloom 祖先过滤 + 文档索引 + 查询结果缓存**，并缓存 Lexbor 的回退解析结果。阶段 56 继续做三类前端的增量强化：选择器改为**增量失效 + 属性/属性值索引 + 右端复合候选 + `:nth-child()`/`:nth-of-type()` + 纯 `#id` 快路径**，正则增加**多分支字面量前缀 / 首字节掩码 / BMH 跳扫**，JS 数值 tier 增加 `mod/pow/bitwise/not/lnot/nip1` 与融合等式分支。

当前形态：

- 生成、寄存器分配、指令编码、重定位、可执行内存：共用 vendored 的 SLJIT；
- 三个前端：QuickJS 正则、CSS 选择器、QuickJS JS 字节码；
- JS 前端默认只编译**纯数值稳定函数**：参数和已初始化局部全部是 number，字节码只含数值、局部、参数、循环、比较/等式分支；
- 数值循环变量不装箱：前 3 个局部驻留 `SLJIT_FR0..FR2`，其余在 `fvar` 的 raw double 数组；表达式栈是 raw double；
- 字符串/对象/属性/数组/调用/异常/闭包整函数不编译，留在 QuickJS 解释器；旧模板 JIT 仅在 `WEBGLANCE_JIT_JS_TEMPLATE=1` 时作为诊断后备启用；
- JS JIT **默认开启**（数值 tier），`WEBGLANCE_JIT_JS=0` 可单独关闭；正则与选择器 JIT 也默认开启，`WEBGLANCE_JIT=0` 一键关掉全部 JIT；

## 2. 共用什么、不共用什么

共用：

- SLJIT 编译器对象、平台后端和 executable allocator；
- `sljit_free_code` 生命周期；
- 统一的 `WEBGLANCE_JIT` 开关和 `wg_jit_stats()` 统计；
- 按 code kind 分池的缓存上限（正则 1024、选择器 512、JS 64）。

不共用：

- JS 前端 IR 是 QuickJS bytecode 上的**数值子集**：raw double 表达式栈、局部寄存器/内存、比较+分支超指令；没有对象/属性/调用 IR；
- 失效条件：正则看 `source + flags + bytecode 指纹`，选择器看 selector 文本，JS 看 bytecode 指针 + 字节副本；
- JS 前端有入口数值 guard、bail 计数和回退；对象属性/调用的 inline cache 不在数值子集内，需要单独的对象 IR 才能做。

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
- 是否兼容 regexJIT、是否有 `^` / `$` 锚点、是否含 `\s`、改写后的字面量前缀。

表上限 1024 条，超过整表清空并释放 `regex_machine` / `regex_match`。

### 4.3 兼容子集

只有同时满足以下条件才走 regexJIT：

- `capture_count == 1`（没有捕获组）；
- `cbuf_type == 0`（8-bit 字符串）；
- pattern 全 ASCII，长度 ≤ 4096；
- 没有 `MULTILINE` / `UNICODE` / `UNICODE_SETS` / named groups；`IGNORECASE` 允许，但只按 ASCII 大小写展开；
- 没有 `(?`、`\b` / `\B`（字符类内的 `\b` 按退格处理）、`\x`、`\u`、`\p`、backreference、数字转义、`\D` / `\W` / `\S`；
- 没有 lazy quantifier；
- `\d` / `\w` / `\s` 会在验证阶段改写成 `[0-9]` / `[A-Za-z0-9_]` / `[ \t\r\n\f\v]`；字符类内的对应写法改写成 class fragment；
- `\n` / `\r` / `\t` / `\f` / `\v` 改写为真实控制字符；regexJIT 只把 `\x` 当字面 `x`，不能直接透传；
- 字符类、`.`、`* + ? {n,m}`、`|`、`()`、`^`、`$` 可以；
- 非 DOTALL 且 pattern 含 `.` 时回退；
- `^` 只允许在 pattern 开头，`$` 只允许在 pattern 末尾；
- `$` 且输入末尾是 `\n` / `\r` 时回退；
- `\s` 遇到 8-bit NBSP（0xA0）时回退解释器，保证 JS `\s` 对 U+00A0 的语义。

不满足就原样调用 `lre_exec_interp`。

### 4.4 ASCII 改写与起始过滤

`build_jit_pattern` 在验证的同时生成一份“regexJIT 能直接吃”的 pattern，避免把 QuickJS 的语法细节带进 Thompson NFA：

- `\d` → `[0-9]`，`\w` → `[A-Za-z0-9_]`，`\s` → `[ \t\r\n\f\v]`；
- 字符类内 `\d` / `\w` / `\s` 分别变成 `0-9` / `A-Za-z0-9_` / 空格控制字符集合；
- ASCII `i`：类外字母 `a` → `[aA]`；类内字母同时输出大小写；范围 `[a-z]` 补 `A-Z`，`[A-Z]` 补 `a-z`，混合范围按交集补；
- 字符类按 token 解析后再输出，拒绝 `[\d-a]` 这类歧义范围、嵌套 `[`、空 class；
- 阶段 56 的起始过滤由 `collect_start_filter` 统一收集，按优先级选择：
  1. 单分支且连续字面量前缀 ≥2 字节：单前缀；
  2. 顶层 `|` 的每个分支都有 ≥2 字节字面量前缀：多前缀集合；
  3. 以上都不满足、但所有分支的首 token 首字节集合可解析：256 位首字节掩码（`first_mask[4]`）。

前缀收集仍会跳过开头 `^`，遇 `[`、`(`、`.`、`|` 等截断，`*`/`?`/`{0,...}` 跟随的字面量回退，`+`/`{min>=1}` 保留。`class_mask` 负责把已改写的 `[...]`（含 `^`、`\d/\w/\s`、范围）展开为 256 位掩码；解析失败就放弃该优化，不影响语义。

执行时：

- 锚定 `^` / sticky：单前缀只对 `base` 做一次 `memcmp`；首字节掩码只检查首字节，不匹配直接 `no_match`；
- 非锚定、单前缀：`find_prefix_bmh`；前缀长度 ≥4 用 BMH 跳表，短前缀仍用 `memchr` + `memcmp`；
- 非锚定、多前缀：`find_any_prefix` 先按前缀首字节并集找候选，再逐个 `memcmp`；
- 非锚定、只有首字节掩码：`find_mask` 线性找首字节落在掩码内的起点；
- `regex_continue_match` 自身会向后扫描，因此一次调用即可覆盖后续起点；
- 命中偏移用 `start + begin` / `start + result_end` 回填 capture 指针。

## 5. CSS 选择器 JIT

### 5.1 接入点

`src/js_dom.cpp` 的 `css_find` / `css_matches` 在 Lexbor 之前加一层：

- `wg_jit_selector_try_find`：支持则自己遍历 Lexbor DOM，按 document order 收结果；
- `wg_jit_selector_try_match`：支持则直接对单节点做右到左匹配；
- 返回 `false` 表示“不是可编译 selector”，原样走 Lexbor。

### 5.2 支持范围

阶段 55 已覆盖：

- 单个 compound：`tag`、`*`、`#id`、`.class`、多 class、`tag#id.class` 等组合；
- 组合子：后代空格、`>`、`+`、`~`；
- 顶层选择器列表：逗号分隔；
- 属性：`[attr]`、`=`、`~=`、`|=`、`^=`、`$=`、`*=`，引号/裸值、`i` / `s` flag；
- 伪类：`:first-child`、`:last-child`、`:first-of-type`、`:last-of-type`、`:only-child`、`:only-of-type`、`:empty`、`:root`；
- 逻辑伪类：`:not(...)`、`:is(...)`、`:where(...)`，参数可以是完整选择器列表，允许嵌套（深度上限 8）。

阶段 56 新增：

- `:nth-child()` / `:nth-of-type()`：`odd`、`even`、`n`、`-n`、`2n+1`、`3`、`+3`；`parse_nth_formula` 解析 A/B 公式，`nth_matches` 判断，`nth_element_index` 只数同 type 兄弟。

未支持项（`:checked`、`:disabled`、状态类伪类、伪元素、CSS 转义、命名空间）返回 `false` 回退 Lexbor；回退结果按 selector 文本缓存在 `js_engine` 里（上限 64 条），避免同一选择器反复 parse。

### 5.3 匹配与代码生成

- 右到左匹配：`match_chain_at` 从最右 compound 开始，`>` 查 parent，后代查所有祖先并回溯，`+` 查最近前一个元素兄弟，`~` 遍历更早兄弟并回溯；
- 递归深度上限 64，防止畸形选择器打爆栈；
- 祖先 BloomFilter：128 bit，FNV-1a 哈希 tag/id/class token；进入后代回溯前先做“肯定不存在”快速否定；
- 每个 compound 用 SLJIT 生成 `int (*)(const lxb_dom_node_t*)`：机器码内联 `node->type` 检查，tag/id/class 约束合并为**一次** `wg_jit_sel_core(node, core_desc*)`，不再为每个约束各调一次 helper；属性与伪类在 C 侧 `match_attrs` / `match_pseudo` 完成。

### 5.4 索引、缓存与失效

- 文档级索引按 document 根懒构建：`id` / `tag` / `class` 桶，阶段 56 增加 `attrs`（属性名）和 `attr_values`（`名\x1f值`）桶；所有桶用 `node_bucket{nodes,members}` 维护，`members` 负责去重，`nodes` 保持插入顺序。
- **增量失效**：`wg_jit_selector_note_mutation(kind,target,added,removed,attr_name,old_value,old_len)` 不再整表清空；属性变更只更新目标节点命中的 id/tag/class/属性桶，子树增删走 `index_add_subtree` / `index_remove_subtree`。`g_generation` 仍用于结果缓存失效，但不再让索引整体重建。
- 查询规划只在**链的最右复合选择器**上取候选桶：右到左匹配从链尾起步，若用左端桶（例如 `ul > li` 取 `ul`），候选节点本身不是 `li`，整条链会判空。合并多链候选时用 `chain_candidates.empty() || part.size() < chain.size()`，首个非空桶能直接落位。
- 纯 `#id` 选择器走 **id 桶快路径**，不再为每个唯一 id 解析/编译选择器；`#n0`～`#n599` 这类批量查询因此从“1000 次编译”降为 1000 次哈希查找。
- 属性变更或节点移动后桶顺序可能变；多链合并/`order_dirty` 时用 `document_order_compare` + `sort_document_order` 恢复文档顺序，排序后清掉 `order_dirty`。
- `querySelectorAll` 结果缓存键为 selector + root：仅 `stop_after==0` 且结果 ≤ 8192 节点时缓存，上限 128 条；
- Lexbor 回退选择器列表缓存在 `js_engine`，引擎销毁时统一释放；
- JIT 代码缓存按 selector 文本，上限 512 条，跨文档复用。

### 5.5 开关与边界

- 默认开启；`WEBGLANCE_JIT_SELECTOR=0` 单独关闭选择器 JIT；`WEBGLANCE_JIT=0` 关闭全部 JIT；
- 这一层只加速 JS 的 `querySelector` / `querySelectorAll` / `matches` / `closest`，不改 litehtml 的样式解析与布局匹配。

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

- 两个 tier：默认尝试**非装箱数值 tier**；只有 `WEBGLANCE_JIT_JS_TEMPLATE=1` 时才回退旧 SLJIT 模板；
- 每个函数编译成一个 `int (*)(JitCtx *)`，进入时先调用 `wg_jsjit_numeric_enter`；
- 数值 tier 不接受 `JSValue` 栈：表达式栈是 `double fstack`，局部是 `double fvar`，参数是 `double farg`；
- 循环变量和前 3 个局部用 `SLJIT_FR0..FR2` 常驻，其余局部在 `fvar` 内存；进入/退出只在边界装箱；
- 比较 + `if_true/if_false` 融合成一条比较后直接跳转，不再生成 bool 中间值；
- 等式 `===` / `!==` / `==` / `!=` 只在**紧跟条件分支**时融合：直接比较 `FR3/FR4` 并按分支语义跳转，不压入 bool；其他形态回退解释器；
- `mod/pow` 与 `& | ^ << >> >>>` 走 C helper（`wg_jsjit_numeric_binary`），helper 调用期间用 `JitCtx::fsp` 同步 raw double 栈顶；
- `not/lnot` 走 `wg_jsjit_numeric_unary`；`lnot` 按“`x==0` 为真、NaN 为 truthy”处理，`not` 按 ToInt32 后取反；
- `nip1` 在三个元素中把栈顶搬到 `[-3]` 并前移栈指针；
- `add_loc` / `inc_loc` / `dec_loc` 直接对浮点寄存器或 `fvar` 做加减；
- `goto` 直接跳；失败走统一 bail 块。

### 6.4 数值 tier 的寄存器与快路径

- `SLJIT_S0=JitCtx*`、`S1=fstack_data`、`S2=double 栈顶指针`、`S3=fvar_data`、`S4=fuel 计数`；
- 浮点 scratch 必须通过 `SLJIT_ENTER_FLOAT(5)` 声明；`sljit_emit_enter` 写成 `SLJIT_ENTER_FLOAT(5) | 5`；
- `SLJIT_FR0..FR2` 保存前 3 个局部，`FR3/FR4` 是算术临时；
- `push_minus1/push_0..7/push_i8/i16/i32/push_const` 直接写 raw double；
- `get_loc/get_arg` 直接读 `fvar`/`FR` 或 `farg`；`put_loc` 直接写回；
- `add/sub/mul/div` 直接 `ADD_F64/SUB_F64/MUL_F64/DIV_F64`；
- `mod/pow` 调 `wg_jsjit_numeric_binary`（`fmod`/`pow`）；`and/or/xor/shl/sar/shr` 也走同一 helper，用 `js_double_to_int32` 按 ECMAScript ToInt32 处理 `NaN/±Infinity/±0/超 2^32`，移位计数 `&31`；
- `neg/inc/dec` 直接浮点取负/加减 1；`not/lnot` 调 `wg_jsjit_numeric_unary`；
- 等式分支：`sljit_emit_fop1(CMP_F64|SET(ORDERED_EQUAL))` 后按 `if_true/if_false` 选择 `ORDERED_EQUAL` 或 `UNORDERED_OR_NOT_EQUAL` 跳转；NaN 不会被判为相等；
- 比较只使用 `SLJIT_ORDERED_LESS` 一种 x86 可安全暴露的 float 条件；`> / <= / >=` 通过交换操作数或“less 取反 + 无条件跳”降级，避免 `SLJIT_ORDERED_GREATER_EQUAL`、`UNORDERED_OR_GREATER` 等不兼容编码导致 `0xC0000409`；
- 入口 `value_to_double` 拒绝 NaN；NaN 参数留在解释器，保证有序比较语义；
- `sync_sp` / `reload_sp` 只在 helper、bail、deopt 边界出现，普通数值 opcode 不再反复写读内存。

### 6.5 受支持子集

默认数值 tier 只接受：

- `push_minus1 / push_0..7 / push_i8/i16/i32`
- `push_const / push_const8`（常量必须是 number）
- `get_loc/put_loc/set_loc`、短 local opcode、`get_loc0_loc1`
- `get_arg` 和短 arg opcode
- `drop / dup / swap / nip / nip1`
- `add / sub / mul / div / mod / pow`
- `and / or / xor / shl / sar / shr`
- `neg / inc / dec / not / lnot`
- `add_loc / inc_loc / dec_loc`
- `lt / lte / gt / gte` 且必须紧跟 `if_true/if_false` 短跳转
- `eq / neq / strict_eq / strict_neq` 且必须紧跟 `if_true/if_false` 短跳转（阶段 56 的融合等式分支）
- `if_true / if_false` 及短跳转
- `goto / goto8 / goto16`
- `return / return_undef`
- `nop`

`numeric_validate` 在编译期拒绝：非数值常量、参数写入、等式后没有条件分支、比较后没有条件分支、branch target 不在指令起点、局部索引越界。局部索引在编译期就是立即数，所以数值 tier 不需要运行时局部边界检查；`fdef` 只保留初始化状态检查。

### 6.6 拒绝的函数

任何对象/属性/数组/闭包/`var_ref`/`call`/`throw`/`catch`/`gosub`/`with`/`this`/`typeof`/`instanceof`/`in`/`new`/`delete`/`for_in`/`for_of`/`iterator`/`generator`/`async` 相关 opcode，数值 tier 直接拒绝，函数留在 QuickJS 解释器。

入口直接拒绝：`func_kind != 0`、构造器调用、`var_ref_count != 0`、`closure_var_count != 0`。

### 6.7 缓存与热度

- 外部缓存最多 64 个函数；
- 每个函数前 2 次调用走解释器，第 3 次达到阈值后编译并执行（`kHotCalls = 3`）；
- 入口 `wg_jsjit_numeric_enter` 一次性检查所有参数和已初始化局部是否为 number；不匹配直接留解释器；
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

### 6.9 燃料与边界

`JitCtx.fuel` 当前为 `2000000`，按 1024 次回边一批扣减（对齐 quickjs-jit 的 `LOOP_POLL_INTERVAL = 1024`）。机器码里用 `S4` 保存本批剩余 tick；每 1024 次回边才调用一次 `wg_jsjit_refill_fuel`，耗尽即 bail。

数值 tier 的边界处理：

- 局部索引：编译期立即数 + `fdef` 初始化检查；
- 栈：`fstack` 容量按 QuickJS `stack_size` 预留，表达式栈指针只在已知 opcode 数量下移动；
- 比较/分支：所有 target 必须是指令起点，`forward_jumps` 在收尾时校验每个 target 都有 label，否则整函数编译失败；
- 燃料：只对向后分支和 `goto` 扣减，不改变正常循环语义。

## 7. 开关与统计

- `WEBGLANCE_JIT=0`：所有 JIT 入口直接回退；
- `WEBGLANCE_JIT_JS=0`：单独关闭 JS 数值 JIT（默认开启）；
- `WEBGLANCE_JIT_JS_TEMPLATE=1`：允许数值 tier 失败后回退旧 SLJIT 模板（默认关闭，避免字符串/对象函数变慢）；
- `WEBGLANCE_JIT_JS_DEBUG=1`：打印 `[jsjit] numeric try/reject/fold/code/bail`；
- `WEBGLANCE_JIT_SELECTOR=0`：单独关闭选择器 JIT（默认开启）；
- 正则、选择器和 JS 数值 tier 默认都开启；
- `--selftest-js` 会在进程内设置 `WEBGLANCE_JIT_JS=1`，确保自检覆盖 JS JIT；
- `wg_jit_stats()` 输出：

```text
regex=<compile>/<hit>/<fallback> selector=<compile>/<hit>/<fallback> js=<compile>/<hit>/<fallback>
```

阶段 56 本机样本（`--selftest-js`，选择器增量索引 / 正则预过滤 / JS 数值扩展）：

```text
[js-selftest] regex=27/25/2 selector=23/96/0 js=6/350/37
```

`WEBGLANCE_JIT=0` 时：

```text
[js-selftest] regex=0/0/57 selector=0/0/0 js=0/0/0
```

## 8. 性能现状

同一页 `build/_bench_jit.html`，60 次 `f(100000)`，共 600 万次循环，`sum=299997000000`：

- JS JIT 关闭：`bench-ms=122–128`（本机多次样本）；
- `WEBGLANCE_JIT_JS=1`：`bench-ms=16–20`；
- 约 **6–7 倍**于解释器，且结果与解释器一致。

数值路径的关键收益：

- 旧模板 318ms 的最大来源是 `s` 超过 int32 后变 Float64，`OP_add_loc` 仍只接受 int+int，后半段每轮走 helper；
- 新 tier 从一开始就用 raw double，循环变量 `i/n/s` 不装箱，局部前 3 个常驻 XMM；
- 比较+分支融合；回边燃料 1024 次一批；
- 同页 `_num1.html`（`i<=n`）、`_num1b.html`（`i<n`）、`_num1s.html`（小 n）、`_num_edge.html`（四种比较/浮点/多局部）、`_num_stress.html`（while + 嵌套循环）均通过，退出码 0。

仍然保留的门槛：

- 只有纯数值函数进 JIT，字符串/对象/属性/调用仍解释执行；
- 非数值热函数会在第 3 次调用尝试一次数值编译，失败后标记 `failed`，之后直接回解释器；
- loop-header OSR 与对象/属性/调用 IC 仍未实现。

### 8.1 页面加载 A/B（默认开 vs 显式关）

基准页 `benchmarks/jit_page_load.html`：head 里记 `t0`，页面内跑 60 次 `benchSum(100000)`（6M 次数值循环），再动态建 600 行表格并强制读一次布局；标题写回 `page-load-ms`、`js-ms`、`sum` 与 `rows`。

运行：

```powershell
pwsh -File tools\bench_jit_page.ps1 -Runs 5
```

本机 5 次中位数：

| 模式 | 页面计时 `page-load-ms` | JS 计算 `js-ms` |
| --- | --- | --- |
| `WEBGLANCE_JIT_JS=0` | 137 ms | 124 ms |
| 默认（JIT 开） | 52 ms | 38 ms |

页面计时约 **2.63x**，JS 计算约 **3.26x**；两种模式 `sum=299997299997`、`rows=600` 完全一致。进程总耗时包含自检固定泵事件，不能直接当作页面加载时间，所以上表只取页内计时。同一基准在阶段 54 曾测到 137 → 48 ms（2.85x），本轮机器负载更高，绝对值上升，但默认开仍稳定快约 2.6 倍。

另用 `webglance.exe --html benchmarks\jit_page_load.html --dump ...` 做一次离屏整链路（含字体加载、解析、布局、导出 PNG）的墙钟对照：JIT 关 414 ms、默认 326 ms；这条口径里启动/字体成本占大头，所以倍率只有约 1.27x，但差值 88 ms 与页内差值 85 ms 对得上。

非数值函数的冷启动门控成本用 `benchmarks/jit_mixed_page.html` 对照：300 个字符串小函数各调用 8 轮，默认开与 `WEBGLANCE_JIT_JS=0` 的 `mixed-ms` 都是 1–2 ms，`acc=22240` 一致；失败函数只尝试一次编译，之后不再进入 JIT，没有可测回退。

### 8.2 正则 / 选择器 JIT 单独基准

`benchmarks/jit_regex_selector_page.html`：1200 个平铺元素，120000 轮正则（`/[a-c]+/` + `/^abc$/`），300 轮 `.x` 全树查询、2000 轮 `#nN` 单点查询、2000 轮 `div` 标签查询。两侧都设 `WEBGLANCE_JIT_JS=0`，只切换 `WEBGLANCE_JIT`，避免 JS 数值 JIT 混入。

```powershell
pwsh -File tools\bench_jit_regex_selector.ps1 -Runs 5
```

本机 5 次中位数：

| 模式 | 正则 | 选择器 |
| --- | --- | --- |
| `WEBGLANCE_JIT=0` | 3355 ms | 45 ms |
| 默认（JIT 开） | 2500 ms | 42 ms |

正则约 **1.34x**，选择器约 **1.07x**；`n=240000`、`m=364000` 一致。该页选择器循环主要是全树 `.x` 和单点 `#nN`，阶段 56 的 id 桶快路径把单点查询拉平，但全树 `.x` 仍占时间，因此倍率低于专注组合子的链式基准。

### 8.3 选择器链基准

`benchmarks/jit_selector_chain_page.html`：600 行 div（class 交替 `x/y`，id `n0`～`n599`，`data-k` 交替 1/0），每行两个 `span.item`；查询循环覆盖 `.x`、`#nN`、`div`、`div.x > span.item`、`div.x span.item`、`div.x + div`、`div.x ~ div`、`[data-k="1"]`、`div:not(.x)`、`div span:first-child`、`div.x, #n1`。

```powershell
pwsh -File tools\bench_jit_selector_chain.ps1 -Runs 5
```

本机 5 次中位数：

| 模式 | 选择器 | 总计时 |
| --- | --- | --- |
| `WEBGLANCE_JIT=0` | 90 ms | 100 ms |
| 默认（JIT 开） | 20 ms | 31 ms |

选择器中位数约 **4.5x**（90 → 20 ms），校验 `n=0`、`m=421250` 一致。阶段 56 的收益主要来自 `#nN` 的 id 桶快路径（1000 次唯一 id 查询不再重复解析/编译），以及增量索引避免了每次 mutation 后整表重建。

### 8.4 正则 ASCII 子集扩展基准

`benchmarks/jit_regex_advanced_page.html`：444000 字节文本（6000 个 74 字符 chunk），三段各 20 轮，所有 pattern 都故意**不命中**，让扫描跑满全文：

- scan：`/zzzz/`、`/[zZ]zzz/`、`/zzz[a-z]+q/`；
- class：`/[0-9]{9}/`、`/[A-Za-z0-9_]+zzzz/`、`/\s+zzzz/`；
- i：`/twain/i`、`/[a-z]+ing/i`、`/[0-9]+q/i`。

两侧都设 `WEBGLANCE_JIT_JS=0`，只切换 `WEBGLANCE_JIT`：

```powershell
pwsh -File tools\bench_jit_regex_advanced.ps1 -Runs 5
```

本机 5 次中位数：

| 模式 | scan | class（`\d/\w/\s`） | i | 合计 |
| --- | --- | --- | --- | --- |
| `WEBGLANCE_JIT=0` | 379 ms | 723 ms | 199 ms | 1301 ms |
| 默认（JIT 开） | 13 ms | 65 ms | 11 ms | 89 ms |
| 倍率 | 29.2x | 11.1x | 18.1x | 14.6x |

校验 `n=0`、`m=0`、`k=40`、`len=444000`。scan 段的 29x 主要来自字面量处理：单个长前缀走 BMH 跳扫，多个分支前缀走并集首字节 + 逐个 `memcmp`，无前缀时的首字节掩码也能在进入 NFA 前排除大部分起点；class 段仍要让 Thompson NFA 逐字符判断数字/单词/空白集合，所以是 11x；i 段消耗在大小写展开后的 class 分支，18x。

### 8.5 WAMR Fast JIT 的边界

这次同时评估了 WAMR Fast JIT，结论是**当前 Windows 构建不能无损开启**：

- WAMR 上游 `runtime_lib.cmake` 对 `WAMR_BUILD_PLATFORM=windows` 直接打印 “Fast JIT currently not supported on Windows” 并把开关清零；
- 强行在 MinGW 下编 Fast JIT 后，`jit_emit_function.c` 在 `WASM_ENABLE_GC=1` 下拿 `WASMType` 当 `WASMFuncType` 用，找不到 `param_count/result_count/types`；
- `wasm_interp_classic.c` 在 `WASM_ENABLE_FAST_INTERP=0` + SIMD 下缺 `HANDLE_WASM_OP_SELECT_128` 等标签；
- Fast JIT 与 GC/SIMD 的这套组合并非官方支持矩阵，强行修会把 WebAssembly GC/SIMD 现有能力拆掉。

因此 WAMR 侧保持现状：`WASM_ENABLE_INTERP=1` + `WASM_ENABLE_FAST_INTERP=1`，即 WAMR 的快速解释器；没有为了一个未获 Windows 支持的 JIT 去关闭 GC/SIMD。若后续接受“无 GC/SIMD”的独立实验构建，再单开 `WEBGLANCE_WAMR_FAST_JIT` profile 评估。

## 9. 验收

- `--selftest-js` 覆盖：
  - `re1`–`re27`：字面量、字符类、锚点、全局/sticky、`\d`/`\w`/`\s`、ASCII `i`、NBSP 回退、前缀预过滤；
  - `sel1`–`sel29`：简单/组合子/属性/伪类/选择器列表/索引与结果缓存/Lexbor 解析缓存；
  - `js1`–`js7`：JS 数值 tier。

- `jitLoop`：for 循环 + `add_loc` / `inc_loc`；
- `jitCond`：while + if；
- `jitArith`：参数和局部变量；
- `jitBad`：字符串参数，验证运行时回退；
- `jitCalc`：`% | & ^ << >> **`（阶段 56 起由数值 tier 的 helper 执行）；
- `jitCmp`：`< <= > >= === !==`（等式只在紧跟分支时融合执行）；
- `_num1.html`：`i<=n`，4 次 `f(100000)`，`n1=20000200000`；
- `_num1b.html`：`i<n`，`n1b=19999800000`；
- `_num1s.html`：`i<=n`，n=3，`n1s=24`；
- `_num_edge.html`：`num-r=20000200000,20000200000,600000,30`；
- `_num_stress.html`：`stress=40600`；
- `_num_fold.html`：常量折叠后 `fold=1200000`。

断言覆盖 `js1..js7` 与 `wg_jit_hit_count(WG_JIT_JS) > 0`。

阶段 56 实测：

```text
[js-selftest] jit = re1:ok|...|re27:ok|sel1:ok|...|sel29:ok|js1:ok|...|js7:ok
[js-selftest] regex=27/25/2 selector=23/96/0 js=6/350/37
[js-selftest] 结果：全部通过
```

`WEBGLANCE_JIT=0` 也跑同一套断言，`regex=0/0/57 selector=0/0/0 js=0/0/0`，全部通过。

iframe / 输入 / HTTP 回归：

- `--selftest-frame`：`frame-geom=ok raw=20 20 400 300`；
- `--selftest-frame-dynamic`：`dynamic-create=one`、`frame-scroll-y=1000`；
- `--selftest-input`：`input-rect=ok`、`check input-text=ok`、`check input-button=ok`；
- HTTP `/frame-page`、`/frame-post-page`、`/frame-srcdoc`：退出码 0。

## 10. P0～P4 状态

| 项 | 状态 | 说明 |
| --- | --- | --- |
| P0 Float64 快路径 / 去 helper / fuel 批量 | 完成 | raw double 栈、Float64 运算、入口 NaN 拒绝、1024 次回边批量燃料 |
| P1 类型反馈 / 入口 guard | 完成（子集版） | 前 2 次解释、第 3 次编译；入口一次检查全部参数/已初始化局部；非数值整函数不编译；bail 计数与 debug 原因 |
| P2 非装箱循环变量 / 寄存器 | 完成 | 前 3 个局部常驻 `FR0..FR2`，其余 raw double 内存；只在出口/回退装箱 |
| P3 超指令 / 边界检查 / OSR | 部分 | 比较+分支、等式+分支、`add_loc`/`inc_loc`/`dec_loc` 超指令；局部索引和栈边界编译期/入口检查；**loop-header OSR 未实现**，当前是函数入口整函数编译 |
| P4 SSA / Phi / LICM / IC | 部分 | 循环变量寄存器化等价于轻量 Phi；常量折叠/常量表达式提升已实现；对象属性/数组/调用 inline cache 未实现，数值子集不含这些 opcode |

未做的两项都是**结构性限制**：QuickJS 单点钩子只在 `JS_CallInternal` 入口，真正 OSR 需要在回边处接管解释器帧；对象/调用 IC 需要对象 IR，不能塞进当前纯数值 tier。二者都需要扩大 R1 钩子和新增 IR，不在本阶段伪装成已完成。

## 11. 后续

- 若要 loop-header OSR：在 `JS_CallInternal` 回边增加第二钩子，携带 pc/stack/locals 的 frame state，编译 loop body 的独立入口；
- 若要对象/属性/调用 IC：新增对象 IR 和 shape/数组快路径，数值 tier 之外单独做；
- 选择器 JIT 已有 profiler 口径（`bench_jit_selector_chain.ps1`）；后续优先补状态类伪类（`:checked`/`:disabled`）和属性选择器的更多快路径，仍以可回退和语义正确为边界；
- 若需要更强的公共 IR/优化器，MIR 是候选，但不是第一版；
- 不改 QuickJS 的 GC/异常模型；JIT 只做“能安全接管的小函数”，其余全回退。

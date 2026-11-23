# 首帧时间到底花在哪：columns 的分解

`columns` 的 40～75 秒首帧一直记在 `[tick-split] js=` 这一个桶里，看起来像"QuickJS 执行慢"。
把它按"跨语言边界"和"脚本自身"拆开之后，结论不是这样。

## 怎么测

`ZCAT_FRAME_STATS=1` 给出现有的 `[tick-split] js=/rebuild=`；
`ZCAT_JS_SPLIT=1` 再加一份 WebGL 方法级统计（每个方法调用次数 + 累计毫秒 + 耗时最高的八个）：

```
[js-split] js=62021.6ms api_calls=825 api_ms=136.3ms api=0.2%
[js-split]   drawElements             calls=5 ms=105.6
[js-split]   generateMipmap           calls=6 ms=11.8
```

实现方式：`js_dom.cpp` 里所有 `js_webgl_*` 都由一张表注册，注册时套一层计时壳
（`JS_NewCFunctionMagic` + `js_webgl_api_timed`），统计数组在匿名命名空间里，
`webgl_api_stats_report` 定义在命名空间外供页面层调用。不开 `ZCAT_JS_SPLIT` 时
注册的是原始函数指针，产品路径零成本。

## 实测（columns，720p，同一台机器）

| 运行 | 首帧 js | WebGL 调用 | WebGL 毫秒 | 占比 |
| --- | --- | --- | --- | --- |
| JIT 开 #1 | 75038ms | 825 | 136.1 | 0.2% |
| JIT 开 #2 | 51680ms | 825 | 136.5 | 0.3% |
| JIT 关 #1 | 44870ms | 825 | 135.4 | 0.3% |
| JIT 关 #2 | 42889ms | 825 | 132.7 | 0.3% |

两个结论：

1. **首帧几乎没有图形工作**：825 次 WebGL 调用、136 毫秒，其中 `drawElements` 只占 5 次。
   columns 的首帧是纯 JS/DOM 的场景搭建（几何生成、矩阵、DOM 操作），不是光栅。
   （真正的 425 次 draw、9 秒光栅发生在后面的帧里。）
2. **JS JIT 在首帧是净亏的**：开 51.7～75.0s，关 42.9～44.9s，慢 7～30s。原因是这一阶段
   几乎每个函数只执行一两次，编译出来的机器码没有再被用到，只有编译开销。

## JIT 为什么在冷代码上这么贵

`src/jit/jit_js.cpp` 的入口 `jit_js_try_call` 在**每一次 JS 函数调用**都要：

- 拿一把全局互斥锁 `g_cache_mu`；
- 用 bytecode 指针做一次 `unordered_map` 查找；
- 命中后为了防"指针被复用"，把**整段 bytecode** `memcmp` 一遍；
- 没到 `kHotCalls=3` 就返回解释器；到 3 次才尝试编译。

也就是说：一次调用 = 锁 + 哈希 + 全字节码比较。函数越大、调用越多，这个钩子越贵，
而它在"函数只跑一两次"的初始化阶段没有任何回报。

## 下一步（按收益排序）

1. 钩子热路径去锁、去 map：缓存"上次命中的 bytecode 指针 + 条目"，指针相同且长度相同
   时直接走条目，只在指针变化时才进 map（仍保留前缀比较防复用）。
2. `kHotCalls` 提到 8～16，并对"整个脚本生命周期内只调用一次的入口函数"完全跳过编译尝试。
3. 编译失败（`e->failed`）已经缓存，但"数值档拒绝"（`[jsjit] numeric try`）也要缓存，
   避免每次调用都重跑一遍数值分析。

做完再用同一组 A/B 复测：目标是 JIT 开 ≈ JIT 关（甚至更快），而不是现在的慢 7～30 秒。

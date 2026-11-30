# 首帧时间到底花在哪：columns 的分解（已定案）

`columns` 的首帧一度是 40～75 秒，全都记在 `[tick-split] js=` 这一个桶里，看起来像
"QuickJS 执行太慢"。逐层拆开之后结论相反：

**其中 40～46 秒花在 `console.log` 往 stderr 写**。stderr 是被外部接走的管道（或板子上的
串口控制台）时，一次写就是 5～10ms，一行 60KB 的日志能卡 8 秒。真正的脚本 + DOM 搭建只有
**0.50 秒**。

## 怎么测（三个开关，全部 env 门控、关掉零成本）

- `WEBGLANCE_FRAME_STATS=1`：现有 `[tick-split] js=/rebuild=`。
- `WEBGLANCE_JS_SPLIT=1`：WebGL 方法级统计（调用次数 + 累计毫秒 + 耗时前八）。统计是累计的，
  而 `js=` 是当帧的，所以报告里打印的是**两次报告之间的增量**，百分比才有意义。
  `WEBGLANCE_JS_SPLIT=2` 时每帧都打印 profile/slowc 明细表，平时只在第一帧打印一次。
- `WEBGLANCE_JS_SLOWC=1`：**跨语言边界**的计时。`deps/quickjs/quickjs.c` 把 `js_call_c_function`
  包了一层，记录每个 C 入口的调用次数与累计毫秒（按函数对象指针归并，名字取 `name` 属性），
  单次超过 150ms 还会打一行 `[slowc-call]`。这是定位"JS 时间里其实全是 C"的关键工具。
- `WEBGLANCE_JS_PROF=1`：QuickJS 栈采样。`quickjs.c` 暴露 `wg_js_prof_capture()`（遍历
  `current_stack_frame`，跳过 C 帧，取出 bytecode 对象与函数名 atom），宿主在中断回调里采样。
  中断计数器是 `JS_INTERRUPT_COUNTER_INIT=10000`，所以只适合看"哪个函数占大头"，
  不适合数指令。匿名函数没有 `func_name`，报告里显示 `?`。

## 实测（columns，720p，同一台机器）

`WEBGLANCE_JS_SLOWC=1` 的边界表（修复前）：

```
[js-slowc] log      calls=368   ms=46471.0     <- console.log
[js-slowc] write    calls=12    ms=265.0       <- document.write
[js-slowc] apply    calls=412   ms=125.0
[js-slowc] generateMipmap calls=6 ms=16.0
```

`console_emit` 内部再细分（`[console-t]`，fmt=拼参数、echo=写 stderr、sink=环形缓冲+日志文件）：

```
len=54    echo=5.1~6.0ms     <- 54 字节也要 6 毫秒
len=62977 echo=8646.2ms      <- 一行 60KB 就是 8.6 秒
```

也就是说瓶颈是 **stderr 这个 sink 本身**（这台机器上约 100KB/s），不是字符串拼接、不是日志文件
（sink 那一步稳定 0.1ms）。页面侧 `LogGLCall` 会把整个顶点缓冲拼成一行 `gl.bufferData(...)`，
几条这样的日志就把首帧拖到分钟级。

同一份代码、同一台机器，只改 echo 策略：

| 运行 | 首帧 js |
| --- | --- |
| 修复前（原样 echo） | 47050ms / 66429ms |
| 只截断到 4KB | 12505ms |
| echo 完全关掉 | **500～542ms** |
| 强制 echo（`WEBGLANCE_CONSOLE_STDERR=1`） | 8523ms |

## 修法

`src/js_dom.cpp` 的 `console_emit`：

1. **默认只在 stderr 是终端时 echo**（`_isatty(_fileno(stderr))`）。被重定向到文件/管道时默认
   不写，因为环形缓冲（600 行）和 `logs/webglance.log` 已经留了完整历史。
2. `WEBGLANCE_CONSOLE_STDERR=0/1` 强制关/开；`WEBGLANCE_CONSOLE_QUIET=1` 只关 echo。
3. 单条 echo **硬截断 4KB**，尾巴补 `[... N bytes truncated]`。这一条与 sink 快慢无关，
   是防止一条日志把帧卡死的下限保护（板子上 stderr 是 115200 的串口时更明显）。

## JIT 的结论要撤回

老版本的这张表（JIT 开 51.7～75.0s、关 42.9～44.9s，"JIT 净亏 7～30 秒"）**是上面那个 stderr
卡顿的噪声**：所有运行都在往同一个慢 sink 写 368 行日志，抖动远大于 JIT 的差异。

修掉 console 之后重测（`src/jit/jit_js.cpp`：`kHotCalls` 3→8 + thread-local 命中缓存 +
前缀比较）：

```
columns_jit_on_a   frames=108 avg_dt=93.6ms
columns_jit_off_a  frames=106 avg_dt=94.9ms
columns_jit_on_b   frames=114 avg_dt=88.7ms
columns_jit_off_b  frames=124 avg_dt=83.0ms
```

开/关在噪声内。`[jit-stats] js=3/14/75` 说明这一页只有 3 个函数被编译、命中 14 次、75 次
回落——本来就是"冷代码占绝大多数"，JIT 在这页既帮不上也拖不累。改动保留的理由是常规动画页
上仍要去掉那次锁 + map + 全字节码 memcmp（`kHotCalls=8` 让编译只发生在真的热的函数上）。

## 还没做的

- `WEBGLANCE_JS_PROF` 只能给函数名，匿名函数是 `?`；要行号得再把 `pc2line` 暴露出来。
- `[js-slowc]` 的名字来自函数对象的 `name` 属性，同名方法（比如多个类的 `src`）会分到不同槽，
  但报告里看起来一样，需要时按调用次数区分。

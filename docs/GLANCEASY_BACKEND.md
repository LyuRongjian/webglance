# glanceasy 作为 WebGL 的 GLES 后端

`deps/glanceasy`（纯 CPU 的 GLES 2.0/3.0 实现，源自 WebGlance 的 Glanceasy painter）现在直接充当
WebGL 的后端。宿主侧只保留一层薄 façade：`src/webgl_host_glanceasy.cpp`。

## 构建

- `CMakeLists.txt` 里新增三个目标：
  - `glanceasy`：把 `deps/glanceasy/src/*.cpp`（21 个）编成静态库。不走 `add_subdirectory`，因为
    glanceasy 自带的 `deps/sljit` 和本项目已有的 `sljit` 目标撞名，且两份 `sljitLir.c` 版本不同。
  - `webglance_glanceasy_engine`：OBJECT 库，引擎源码用 `webgl_host_glanceasy.cpp` 替掉
    `webgl_host.cpp`。
  - `webglance_glanceasy`：可执行，链接 litehtml / lexbor / quickjs / wamr / SDL3 / sljit / glanceasy。
- JIT：`glanceasy` 的 GLSL JIT 复用本项目的 sljit（已验证 `glsl_jit.cpp` 能用 webglance 的 sljit 头编译）。
  `-DWEBGLANCE_GLANCEASY_NO_JIT=ON` 可整块关掉。
- 头文件：`include/GLES3` 走 `KHRONOS_STATIC`，并放在 include 顺序最前，避免用到 SDL3 自带的 GLES 头。

## 宿主 façade 要点

- 一个 canvas 一个 `GlanceasyContext`，`make_current()` 比对 `glanceasyGetCurrentContext()` 后切换。
- 句柄即 GL 名字；shader/program 另存源码与 info log；buffer 另存 CPU 影子，只服务
  `webgl_get_buffer_sub_data`（glanceasy 没有 `glGetBufferSubData`）。
- `webgl_pixels` 用 `glanceasyGetPixels`（top row first，不需要软件画家那样的整幅行翻转）。
- uniform 调用前用 `bind_program()` 保证 location 所属 program 已 use。
- 状态缓存 `gl_cache` 直接回答 `webgl_get_parameter_*`，避免每帧回读 GL。
- **深度纹理格式补位**：WebGL1 的 `WEBGL_depth_texture` 用不带宽度的 `GL_DEPTH_COMPONENT(0x1902)`，
  glanceasy 对 0x1902 直接 `GL_INVALID_ENUM`，FBO 变成 `0x8CD6 INCOMPLETE_ATTACHMENT`。
  `map_internal_format()` 按 type 补成 `DEPTH_COMPONENT16/24/32F`，`DEPTH_STENCIL → DEPTH24_STENCIL8`。
  这一条让 field / electricflower 从"整页 JS 抛异常、0 draw"恢复成正常渲染。

## 分辨率预算（允许损失精度的通用档）

`GLANCEASY_PIXEL_BUDGET`（像素数，默认 0=不限制）把 drawingBuffer 等比压进预算，落在
`webgl_create` / `webgl_resize` 里算出 `render_scale`，随后：

- `webgl_viewport` / `webgl_scissor` 把逻辑坐标 × scale 后下发；**只对默认 framebuffer 或"自己也被缩过"
  的 FBO 生效**。这一点很关键：cubemap 的 256×256 面、blur 的 320×720 FBO 如果被误缩，内容只画进一角，
  dcube 的反射贴图会大面积变成纯蓝。
- `webgl_tex_image2d` 对 `data == null && level == 0` 的渲染目标纹理按 scale 分配：
  canvas 同尺寸的、cubemap 六面的、以及（默认开启，`GLANCEASY_SCALE_TARGETS=0` 可关）所有 ≥16px 的空纹理。
- `webgl_renderbuffer_storage` 对与 canvas 同尺寸的深度/模板同样缩。
- 纹理/渲染缓冲/FBO 分别在 `tex_scaled` / `rb_scaled` / `fbo_scaled` 里记账，viewport 靠它决定缩不缩。

## 修掉的 JIT 回落（性能关键）

`GLANCEASY_DEBUG_JIT=1` 现在会打具体构造（`expr kind=… line=… builtin=… op=… type=…`），
不再是笼统的 `could not lower shader`。据此修了三处：

1. **内联函数的局部变量没有槽位**（columns 4.6s/帧、field 的元凶）
   `Function::locals` 解析器从来没填过，所以 `EmitUserCall` 只给形参分配了槽，函数体里任何
   `vec4 shadowCol = texture2D(...)` 都会失败，整个 stage 掉回解释器。
   现在 `EnsureLocalSlot()` 按需分配（`slot_map` 不够长还会扩），读写都走它。
2. **`||` 没有 lowering**（aquarium 顶点阶段）：`EmitLogical` 只实现了 `kLogicalAnd`，补上 `kLogicalOr`。
3. **复合赋值里的普通乘法**（electricflower 顶点阶段）：`EmitAssignment` 的 `kMultiply` 无条件走
   `EmitMatrixMultiply`，`vec4 *= float` 直接失败；改成只有任一侧是矩阵才走矩阵乘，否则逐分量
   `SLJIT_MUL_F32`（scalar 广播）。

修完 11 个页面全部 `jit=x/x/0`（无回落）。columns 4586ms → 335ms（13.7×），field 359 → 268ms。

## 640×360（`GLANCEASY_PIXEL_BUDGET=230400`，桌面 x64）实测

| 页面 | 帧间隔 | frags | draws | verts | 备注 |
| --- | --- | --- | --- | --- | --- |
| dynamic-cubemap | 252ms | 494k | 176 | 122k | fps 4；反射正确 |
| field | 268ms | 562k | 5 | 6k | 默认 "a few" 草量 |
| aquarium | 541ms | 1.15M | 611 | 150k | 水深模拟多 pass |
| blob | 116ms | 46k | 4 | 14k | 三角细缝仍在 |
| fishtank | 462ms | 530k | 5 | 2k | 玻璃多层透明 |
| city | 769ms | 2.12M | 202 | 1.39M | 顶点量最大 |
| toon-shading | 196ms | 255k | 100 | 144k | |
| electricflower | 2133ms | 2.73M | 4 | 134k | 12× overdraw，页本身如此 |
| imagesphere | 132ms | 303k | 50 | 29k | |
| multiple-views | 135ms | 129k | 180 | 37k | fps 7.4 |
| columns | 335ms | 536k | 5 | 10k | 阴影正确 |

全分辨率（不设预算）下 dcube 仍在 ~550ms 量级，说明预算档是当前唯一有效的通用手段。

## 诊断开关

| 变量 | 作用 |
| --- | --- |
| `GLANCEASY_STATS=1` | 每帧打 `[glanceasy] f/dt/draws/verts/frags/written/tris jit=a/s/fallback/dispatch` |
| `GLANCEASY_PROF=1` | 每帧打 `[glanceasy-prof] draw/clear/tex/read/state` 累计耗时 |
| `GLANCEASY_DEBUG_DRAW=1` | 每次 draw 打 run/resolve/shaded/target 与 `interp/shader/store` 拆分 |
| `GLANCEASY_DEBUG_PROFILE=1` | 打开逐片段计时的采样（很重，仅用于拆分占比） |
| `GLANCEASY_DEBUG_JIT=1` | 打回落原因（含表达式 kind/line/builtin/op/type、语句 kind/line） |
| `GLANCEASY_PIXEL_BUDGET` | 像素预算，0=全分辨率 |
| `GLANCEASY_SCALE_TARGETS=0` | 关掉"所有空纹理都跟着缩"，只缩 canvas 尺寸与 cubemap 面 |
| `GLANCEASY_DUMP_GL` | 首帧像素抽样 |
| `GLANCEASY_DEBUG_FBO2` | 打 `[fb2]` FBO 状态 |

## 已知问题

- electricflower 的 2.7M 片段是页面自身的叠层加法混合，降分辨率之外没有通用解。
- dcube 在 640×360 下 GL draw 只占 ~40%，其余是 JS（176 draw 的对象管理）与贴图/合成。
- blob 球体之间的三角细缝、fishtank 玻璃的竖向条纹仍在。
- glanceasy 自带单测 183 tests / 79 failed checks（Linux 与 Windows 一致，属该快照 API 层与测试不同步，
  不影响 WebGL1 页面路径）。

## 9. 片段开销拆账（2026-11-27 追加）

新增两个 JIT 级计时（`GLANCEASY_JIT_PROF=1`，配合 `GLANCEASY_STATS=1` 打印）：

- `[glanceasy-jit] frag_tex=..ms frag_builtin=..ms`：`textureCube/texture2D` helper 与
  `JitBuiltin`（非快速内建）在本帧内的累计耗时，按帧差分。
- `GlanceasyJitStats` 新增 `texture_ns / builtin_ns / matrix_ns`（`matrix_ns` 目前恒 0，占位）。
- 叠加 `GLANCEASY_DEBUG_DRAW=1` + `GLANCEASY_DEBUG_PROFILE=1` 可拿到每次 draw 的
  `interp / shader / store` 微秒数（其本身有 rdtsc 级开销，只看比例）。

dynamic-cubemap @1280x720、`GLANCEASY_PIXEL_BUDGET=230400`（内部 640x360）：

| 阶段 | 耗时 | 说明 |
|---|---|---|
| 帧间隔 | 187~189ms | fps=6 |
| GL draw | 119~121ms | 176 draw / 121.7k verts / ~497k frags |
| ├ interp | ~22ms | 每像素重心插值 |
| ├ shader | ~78ms | 其中 textureCube 27ms、JitBuiltin 0ms |
| └ store | ~17ms | 深度/模板/混合写回 |
| JS + 合成/贴图 | ~55ms | 页面侧 tdl 逐 draw 调用 + 720p 上采样 blit |

结论：**片段着色占绝对大头，且算术部分已到 ~180ns/片元（约 2 周期/浮点操作）**，
接近标量代码的天花板；`JitBuiltin` 为 0 说明内建已经全部走 `JitFast*` 内联，
没有落到通用 helper。再往下只能靠 SIMD（sljit 的 SIMD API 只支援 AND/OR/XOR/SHUFFLE，
没有 packed 浮点加减乘除），或减少着色片元数量。

## 10. textureCube 的 RGBA8 快速路径

`SampleTextureCube` 原路径每个 tap 都走 `remap_tap`（跨面重映射 + 边界判定 + 格式分派），
线性过滤一次要 4 次。新增分支：面图为 8 位 RGBA、非 sRGB、`filter == GL_LINEAR` 时直接做
`BilinearRgba8`（NEON 上本就是四通道并行），坐标越界改 clamp 而非跨面 remap。

实测 dcube 230400：texture 40.1ms → 27.2ms，GL draw 134ms → 119ms，帧间隔 202ms → 188ms。
视觉对照 `build\_cp2_dynamic-cubemap.png`（铬球反射 lobby 完整）、`build\_cp2_aquarium.png`
（552ms，与改前一致）无回归。代价是立方体面最外半像素的采样改为 clamp，反射贴图边缘
理论上有极细接缝，实测不可见。

## 11. 宿主侧：canvas 贴图是第二大项

`WEBGLANCE_FRAME_STATS=1` 的 `[page-repaint]` 行现在多了 `canvas_blit`，量的是
`draw_canvases()`（把 WebGL 的 drawingBuffer 上采样贴进 720p 帧缓冲）一步的耗时。

dcube @230400 实测：整帧 163~167ms = 片段着色 ~119ms + canvas 贴图 **22.7ms** + 页面重绘
其余 ~7ms + 事件循环/呈现。`columns` 更明显：整帧 375ms 里贴图 31.7ms。

原因是窗口内容区是 1276x688，drawingBuffer 640x360，比例 1.994 不是整数，走了双线性：
每像素 4 次取点 + 12 次浮点乘加，约 24ns/px。

本轮加了两条路径（`render_blit_rgba`）：

1. **严格整数倍**（w==iw*k && h==ih*k，k∈[2,4]，整块可见且 opacity=1）：块复制，默认开启。
   本机窗口比例 1.994，实际不会命中，留给真正 2x/3x 的嵌入式场景（目标板大概率是整数倍）。
2. **最近邻查表**：`WEBGLANCE_BLIT_NEAREST=1` 才启用。贴图 22.7ms → 16.0ms、整帧少 ~6ms，
   代价是非整数比例的列会被不规则重复，铬球反射面上能看到细密条纹（对比
   `build\_bl_dc.png` 双线性 vs `build\_bn_dc.png` 最近邻），所以默认关。

下一步若还要这块：双线性的内层是 4 通道浮点，可用 SSE2（x86）/ NEON（目标板）一次算 4 通道，
预期 22.7ms → 8ms 左右，且不掉画质。

## 12. 与已移除的 zcat 后端对照（删除前最后一测）

方法：同一份宿主层源码、同一套参数（1280×720 窗口，像素预算 230400），每页单进程跑 12s，
用 `[page-repaint]` 行数当帧数，取进程累计 CPU 除以帧数（比墙钟稳定，排除了截图/调度抖动）。
原始数据在 `build\_ab_cmp.json`。

| 页面 | zcat 帧数/CPU | zcat ms/帧 | glanceasy 帧数/CPU | glanceasy ms/帧 | ga/zcat |
|---|---|---|---|---|---|
| dynamic-cubemap | 71 / 9.88s | 139 | 72 / 10.45s | 145 | 1.04 |
| blob | 80 / 9.86s | 123 | 96 / 9.28s | 97 | 0.79 |
| columns | 72 / 9.94s | 138 | 32 / 10.86s | 339 | 2.46 |
| field | 68 / 10.11s | 149 | 40 / 10.86s | 271 | 1.82 |
| aquarium | 23 / 11.14s | 484 | 18 / 11.16s | 620 | 1.28 |
| electricflower | 42 / 11.06s | 263 | 5 / 11.72s | 2344 | 8.9 |

结论：zcat 在 4/6 页更快，glanceasy 只在 blob 反超。差距集中在 **columns / field / electricflower**，
这三页的共同点是片元计算重、且 zcat 后期做了 CSE、IR、fastmath、自适应档位与 4 通道 SIMD 光栅化，
而 glanceasy 是标量 sljit JIT（实测 dcube 已到 ~2 周期/浮点操作，标量接近天花板）。
blob 反超说明纯几何/状态开销这条路 glanceasy 更省（每帧 draw 调用少、JIT 后无解释开销）。

另一套"10s 数 `[tick-split]`"的计数法噪声极大（dcube 算出来 400ms/帧，与 `[glanceasy] dt=163ms`
自相矛盾），已弃用；上表是 `[page-repaint]` 计数法，稳定可复现。

这条对照是**删除前**的定版性能事实：删掉 zcat 后没有回退能力，若以后要追这几页的帧率，
要么在 glanceasy 上补 SIMD（sljit 无 packed 浮点 API，需 `sljit_emit_op_custom` 发 NEON），
要么恢复旧后端（HEAD `ac4b1f8` 里可 `git checkout` 出来）。

## 13. 旧后端（zcat）的移除

2026-11-27，对照做完后按用户要求把旧软件光栅后端整条线删掉，仓库内 `zcat` 关键字归零。

删掉的构建目标：`zcat_gles`、`zcat_gles_smoke`、`zcat_gles32_probe`、`webglance_zcat`、
`webglance_zcat_engine`（CMakeLists 两段块整体移除）。

删掉的源码/测试/工具/文档：`src/zcat/gles_zcat.cpp|.h`、`gles_stubs.inc`、`GLES2/`、`GLES3/`
全部头文件、`src/webgl_host_zcat.cpp`、`tests/zcat_gles_smoke.cpp`、`zcat_gles32_probe.cpp`、
六个 `zcat_*.html` 用例、`tools/gen_zcat_gles_stubs.py`、`run_zcat_drag.cmd`、`run_zcat_island.cmd`、
`docs/ZCAT_GLES3_PLAN.md`、`docs/ZCAT_RENDER_SCALE.md`。

**没有删的是画家模块**：`src/zcat/zcat.cpp|zcat.h` 改名成 `src/swpaint/swpaint.cpp|swpaint.h`
（`namespace mini_ele::swpaint`）。它是 `webglance`（PortableGL 后端）的软件光栅实现，删了会直接坏掉
那个目标。随之统一了命名：`webgl_is_immediate_sw` / `webgl_set_immediate_sw` / `webgl_frame_empty`、
`gl->sw_paint`、`webgl_host.cpp` 里 32 个内部 static 一律 `sw_*`、诊断 env 前缀 `ZCAT_*` → `WEBGLANCE_*`
（`WEBGLANCE_PIXEL_BUDGET`、`WEBGLANCE_EDGE/TRACE/ZBUF`、`WEBGLANCE_PAINTER`）。外部脚本若还写
`ZCAT_*` 会静默失效，需同步改名。

移除后验证：`webglance_glanceasy` 与 `webglance` 均重新构建通过（Ninja/Release，零 error）；
`webglance_glanceasy` 跑 dcube 正常出帧（`[glanceasy] f=50 dt=154.6ms`，1280×720 窗口 + 230400 预算）；
`webglance` 跑 blob 由画家接管（`[swpaint] C 软件画家后端接管 WebGL`）。

## 14. FBO 尺寸诊断 + 扫描线光栅化（2026-11-27 第二轮）

### 14.1 先加了一把尺子：`WEBGLANCE_FBO_STATS=1`

宿主的 `[fbo]` 行每 10 帧（前 5 帧每帧）打一张快照：每个 FBO 的颜色/深度附件实际尺寸、
`scaled` 标记、这段期间的 draw 次数、提交顶点数、以及 `fill`（附件面积 × draw 次数）。

结论（`GLANCEASY_PIXEL_BUDGET=230400`）：

- 离屏 pass **全都缩过了**：dcube 的六个立方体面 120×120（深度 256×256）、field 的 480×480/120×480、
  columns 的 shadow map 240×240（深度 renderbuffer 512×512 未缩，但 viewport 跟着颜色附件缩成 240）、
  ef 的 678×339。也就是说“离屏漏网”这条假设被证伪，缩放语义没问题。
- 真正的坑在**三角形装配**，不在着色：electricflower 的 flower pass 是 134400 顶点、
  **包围盒面积 4.3 亿像素**，实际着色只有 204 万片段 —— 包围盒是真实覆盖的 210 倍。
  这些花瓣是又长又薄的面片，旧实现按包围盒逐像素跑边函数，等于给空气付 98% 的钱。

### 14.2 扫描线区间替代包围盒扫描

`glanceasy_raster.cpp` 的 `DrawTriangle` 改掉了“8 像素一段 + 端点测两次边函数”的写法：

- 每行先解三条边（w0、w1、1-w0-w1）的零点，得到这一行**保证在三角形内部**的 x 区间；
  区间内像素直接着色，只有两端各 1 个像素做覆盖测试（先浮点符号判，±2e-4 以内的才走定点 top-left 判定）。
- 区间外的列直接跳过（整行空就直接 continue），不再逐像素扫包围盒。
- 新增的 `[draw] … rast=tris/bbox_px/cov_calls/span_rows`（`GLANCEASY_DEBUG_PROFILE=1` 时打印）
  就是用来盯这个的：ef 改前 `cov_calls≈949 万`、`bbox_px=4.3 亿`；改后 `cov_calls≈4300`。

正确性：glanceasy 自带 visual 用例仍是 **15 例 1 失败（02_triangle，改前就失败）**，与基线一致；
blob 的球面细缝、地面锯齿在改前截图里同样存在，不是新引入的。

### 14.3 收益（1280×720，预算 230400，每帧 CPU ms）

| 页面 | 改前 | 改后 | 变化 |
|---|---|---|---|
| electricflower | 2344 | **498** | 4.7× |
| field | 271 | 244 | -10% |
| aquarium | 620 | 586 | -5% |
| dynamic-cubemap | 145 | 136 | -6% |
| blob | 97 | 93 | -4% |
| columns | 339 | 341 | 噪声内 |

### 14.4 由此确定的下一步

改完之后各页的账很清楚了：

- **electricflower**：498ms 里约 340ms 是片元着色（2.4M 片段/帧，过绘制 5 倍），光栅化只占 ~180ms，
  其中 3.9M 行的“解区间”还没消掉（每行 3 次除法，可预存倒数降到乘法，预计再省 60~100ms）。
- **columns**：341ms 里 shadow 之后的柱体 pass 单 draw 就 145ms/21.7 万片段 ≈ 670ns/片元，
  是 dcube 的 3.7 倍 —— 纯片元算术（PCF 阴影 + 切线空间法线 + 高光）。缩放和光栅都动不了它。
- **aquarium** 586ms、**field** 244ms 同理，都是片元算术。

也就是说：光栅化这条线基本榨干了（除了上面那点除法），**剩下的墙是标量片元着色**。
要往 720p/30fps 走，只有两条：① sljit `op_custom` 发 NEON/SSE 做 4 通道片元着色（大工程，预期 2~3×）；
② 继续压片元数量（更低预算上采样，或者更狠的近似）。这两条都还没开工。

## 15. 平台分层规则：平台无关直接改，平台相关必须走编译开关

这一轮开始按一条硬规则改动：**纯 C++ 算法/执行顺序属于平台无关，直接改；SIMD、内联汇编、
ABI/寄存器假设属于平台相关，一律用宏 + CMake option 包住**，保证同一份源码能在 x86 上开发调试、
在 ARMv7 上换成 NEON、出问题时能一键退回纯标量。

### 15.1 平台无关：扫描线区间去掉逐行除法

`glanceasy_raster.cpp` 的 `DrawTriangle` 里，原来每扫一行都要为三条边各算一次
`x = y * step_inv + ...` 形式的除法（`slope` 每次都现算）。改成：

- `step0/step1` 在进入 `for (y...)` 之前算好，并顺带预存 `inv_step0/inv_step1/inv_step01`
  （`fabs(slope) > 1e-12f ? 1/slope : 0`）；
- 区间约束改成 `constrain(value, inv)`，用 `px - value * inv` 求边界，靠 `inv` 的符号决定
  这条边是 lo 还是 hi（第三约束传 `-inv_step01` 以保持原来的上下界语义）。

数学上等价：边界的 x 只有一个真实根，用倒数的符号代替斜率的符号即可，不需要再除一次。

收益（1280×720、预算 230400、每帧 CPU ms）：electricflower 498 → **469**、field 244 → **239**、
dynamic-cubemap 136（不变）。桌面 x64 上收益有限（有硬件除法），但这正是 A7 的痛点 ——
Cortex-A7 没有浮点除法指令，`vdiv` 走的是库函数调用，每行省 3 次除法在板上比在桌面上值钱得多。

### 15.2 平台相关：`GLANCEASY_HAVE_NEON` / `GLANCEASY_HAVE_SSE2`

原来引擎里有 11 处 `#if defined(__ARM_NEON)`，散在 `glanceasy_fastmath.cpp`(7)、
`glanceasy_texture.cpp`(2)、`glsl/glsl_jit.cpp`(2)。现在全部收敛到
`src/glanceasy_simd.h` 的两个判据宏：

```c
#if !defined(GLANCEASY_NO_SIMD) && defined(__ARM_NEON)
#define GLANCEASY_HAVE_NEON 1
#endif
#if !defined(GLANCEASY_NO_SIMD) && (defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
#define GLANCEASY_HAVE_SSE2 1
#endif
```

引擎源码里现在**只剩 `glanceasy_simd.h` 这一处**出现 `__ARM_NEON`，其余全部写成
`#if GLANCEASY_HAVE_NEON`，并各自 `#include "src/glanceasy_simd.h"`。

`glanceasy_simd.cpp` 同时补了 SSE2 实现（`<emmintrin.h>` + 一个 `HorizontalSum(__m128)` 辅助），
覆盖 `Dot / Scale / Add / Sub / Mul / FillRgba / FillU16 / FillU8`；此前只有 NEON 分支，
x86 上这些函数是纯标量。

CMake 侧（`CMakeLists.txt`，`add_library(glanceasy STATIC ...)` 之前）：

```cmake
option(WEBGLANCE_GLANCEASY_SIMD "glanceasy 的 NEON/SSE2 向量化路径" ON)
# OFF 时只给 glanceasy 目标加 PRIVATE GLANCEASY_NO_SIMD=1
```

验证结果：

- `-DWEBGLANCE_GLANCEASY_SIMD=OFF`（纯标量）与 `=ON`（SSE2）两种配置都零 error 编译通过；
- `glanceasy_unittests` 183 tests / 79 failed checks、`glanceasy_visual_tests` 15 例 1 失败（02_triangle），
  与改动前基线完全一致；
- SIMD=ON 重跑 electricflower 479ms，截图（`build\_simd_ef.png`）与改动前一致，无视觉回归。

### 15.3 ARM 侧的真实状态：代码就位，从未验证

必须写清楚：**这套 NEON 分支从来没有在 ARM 上编译过。** 本机只有
`arm-none-eabi-g++`（裸机工具链，没有 glibc/sysroot），没有 `arm-linux-gnueabihf-g++`，也没有 clang，
所以 RV1106G3 上的情况全是未知：

- glanceasy + sljit 在 ARMv7 上能否整体编过；
- sljit 的 ARM 后端是否支持当前 JIT 用到的指令组合；
- NEON 分支的 `vld1q/vst1q` 对齐与别名假设是否成立。

上板顺序建议：先用 `-DWEBGLANCE_GLANCEASY_SIMD=OFF` 跑通标量（至少能出图、不崩），
再开 ON 做同页对比，用截图和 `[glanceasy] f=/dt=` 判断是"更快"还是"更快但画错"。
这也是加编译开关的直接理由：板上第一次跑必须有一个已知安全的退路。

## 16. 纹理 LOD 与片元插值的通用优化（含一次回归复盘）

这一节只做平台无关的事：mip 选层快路径、`log2` 替换、每片元除法收敛。全部落在 `deps/glanceasy`，
没有任何 `#ifdef`，也没有新增编译开关；唯一的环境变量是纯诊断用的 `GLANCEASY_DEBUG_TEXDUMP`。

### 16.1 mip 直接寻址快采样

通用 `SampleTexture2D` 每次采样都要重走一遍"取 image / 判格式 / 算 wrap / 逐级 fetch"的分派。
对 `LINEAR_MIPMAP_*` 的 RGBA8 纹理，这些判断每帧要重复几百万次。新加的
`glanceasy::SampleTexture2DRgba8MipFast` 把 mip 链提前摊平成指针数组：

- `CachedTexture2D` 增加 `direct_mip_rgba8 / mip_pow2_s / mip_pow2_t / mip_level_count /
  mip_max_level / mip_levels[kMaxCachedMipLevels=14]`，在 `BuildCachedTexture2D` 时一次填好；
- 采样时 `level = clamp(lod, 0, mip_max_level)`，`floor` 取基准级、`frac` 做两级混合，
  `*_MIPMAP_NEAREST` 直接取最近级；
- 2 的幂尺寸 + `REPEAT` 时越界用按位与（`mask = w-1`）代替取模，非 2 的幂仍走 `WrapTexel`。

命中条件收得很紧：`samples==0`、identity swizzle、`!mask_alpha`、`mag_filter==GL_LINEAR`、
`min_filter ∈ {LINEAR, LINEAR_MIPMAP_NEAREST, LINEAR_MIPMAP_LINEAR}`、wrap 只有
`CLAMP_TO_EDGE/REPEAT`、且每级 RGBA8 非空、非 sRGB。

出口做了统一：`TextureSampler` 新增虚接口 `Sample2DFastLod(unit, u, v, lod, out)`，
`Pipeline` 侧再分派到 `SampleTexture2DRgba8Fast`（单级）或 `SampleTexture2DRgba8MipFast`（mip 链）。
JIT 里原来在算 LOD 之前先试一次单级快路径，现在改成 **LOD 算完后再调 `Sample2DFastLod`**，
命中即返回，省掉通用 `Sample2D` 的第二次查找与格式分派。

columns 实测（`GLANCEASY_DEBUG_TEXDUMP=1`）：

```
[texdump] slot=0 id=3 size=1024x1024 levels=11 min=0x2703 wrap=0x2901/0x2901 direct=0
[texdump] slot=2 id=1 size=240x240  levels=1  min=0x2601 wrap=0x812f/0x812f direct=1
[texstat] fast=519320 miss=0 generic=522568 mip=0 mipfast=454152
```

即两个 1024² 的 mip 纹理（岩石色/法线）基本都走 `mipfast`，240² 的 shadow map 走 `direct`。
收益：columns 341 → 285ms、aquarium 586 → 527ms（同预算 230400）。

### 16.2 `std::log2` → `fastmath::Log2`

`glsl_jit.cpp`（3 处）与 `glsl_eval.cpp`（4 处）的 `std::log2(rho)` 全部换成引擎自带的
`glanceasy::fastmath::Log2`（位运算取指数 + 8 阶多项式，`x==0 → -Inf`、`x<0 → NaN`、subnormal 归一化）。
LOD 只用来选 mip 级，±0.001 的误差落在 `frac` 的混合权重上，肉眼不可见。

### 16.3 每片元除法收敛

`Pipeline::Interpolate` 原来对每个 varying 各做一次透视插值求梯度，等价于每 float 3 次除法。
改成先算 `s0/s1/s2`、`inverse_sum`、`1/inverse_sum` 一次，随后每个 varying 只做乘加；
梯度的两个分母 `denom + dx_sum`、`denom + dy_sum` 也只各求一次倒数。interp 从 39ms 降到 24ms
（columns 最大 pass，218k 片元）。

### 16.4 回归复盘：`varyings_dx/dy` 的契约是"下一像素的值"

这一轮我先做了一个看似安全得多的近似：把 varying 梯度按三角形/按行缓存，省掉每片元的两次透视插值。
结果 columns 的沙地、石柱纹理**整体消失，画面变成纯色平板**（`build\_shot2_cols.png`），
构图与阴影都还对，只是贴图糊成一片。排查过程值得写下来：

1. 先怀疑"按三角形缓存"太粗，改成按行重算 —— **现象不变**，说明不是采样点位置的问题；
2. `GLANCEASY_DEBUG_LOD=1` 打出 `[jitlod] rho=84.001 lod=6.392 coord=0.000 0.082 dx=0.002 ...`。
   `rho=84` 明显不合理：`dx=0.002` 乘 1024 只有 2 texel/pixel。而 `84 ≈ 0.082 × 1024`，
   正好等于 **coordinate 的 v 值本身**，不是它的差；
3. 回到 `JitTexture` 的隐式 LOD 代码：

```cpp
const float dx = (project(runtime->varyings_dx[off + i], ...) - current) * scale;
```

   着色器侧用的是 `(dx_array[i] - current)`，也就是说 **`varyings_dx/dy` 存的必须是
   "像素 x+1 / y+1 处的插值结果"，不是"梯度"**。我当初按梯度语义写，于是
   `dx_array - current` 变成了 `梯度 - 当前值 ≈ -当前值`，LOD 直接飙到 6.4，全部落到 1024² 的粗 mip。

   改成存"下一列/下一行的值"后 `rho=2.661 lod=1.412`，纹理回来了。

4. 但**纹理虽然回来，表面出现了细密菱形网格**（`build\_fix_cols.png`）。
   用逐片元精确版对照（`build\_ex2_cols.png`）网格消失 —— 说明是"LOD 在行内恒定"造成的
   mip 级跳变，不是快采样路径的问题；
5. 量化代价：缓存在 261ms、精确版 283ms，**只差 7%**。

结论：**7% 换一片肉眼可见的 mip 条纹不值，梯度缓存整体回退**，`Interpolate` 保留"逐片元精确 +
除法收敛"，`Pipeline` 里的 `deriv_cache_*` 成员与 `GLANCEASY_EXACT_DERIV` 调试开关一并删除。
现在 columns 285ms（原 341ms），截图与改动前基线 `build\_span_columns.png` 逐块一致。

顺带记两个坑：`glanceasy_unittests`（183/79）与 `glanceasy_visual_tests`（15/1）**对这类
"mip 选层错到 6 级"的回归完全不敏感**，只能靠真页截图对比；而 `GLANCEASY_DEBUG_LOD` 的
`rho` 是判断导数链路是否正常的第一个抓手 —— 正常情况下它应该等于"每像素走多少 texel"。

### 16.5 现状基准（1280×720，`GLANCEASY_PIXEL_BUDGET=230400`，单进程 14s 均值）

| 页面 | 本轮前 | 本轮后 |
| --- | --- | --- |
| columns | 341ms | **285ms** |
| aquarium | 586ms | **527ms** |
| field | 244ms | 266ms |
| dynamic-cubemap | 136ms | 147ms |
| blob | 93ms | 93ms |
| electricflower | 469ms | 529ms |

只有 columns / aquarium 落在噪声带外（这两页是 mip 纹理重的），field / dcube / ef 的差异属于
±10% 测量抖动（ef 历史区间本来就有 469~548）。

columns 最大 pass 的拆账（218k 片元、207ms）：`interp=24.4ms`、`shader=162.7ms`（其中
`frag_tex=111ms`）、`store=8.9ms`。折算下来 **~170ns/texel-tap、~766ns/片元**，说明下一步的
大头不在采样分派，而在标量着色本身 —— 4 通道 SIMD 片元着色（sljit `op_custom` 发 NEON/SSE）
仍是唯一能上量的杠杆，且必须挂在 `GLANCEASY_HAVE_NEON/SSE2` 之下。

### 16.6 本节陷阱清单

- 改 `varyings_dx/dy` 之前先确认语义：它是"下一个像素的插值结果"，任何"存梯度"的写法都会让 LOD 失真；
- 任何梯度/导数的近似都要用真页截图验，单测覆盖不到；
- `GLANCEASY_DEBUG_LOD` / `GLANCEASY_DEBUG_TEXDUMP` 是这两类问题的首选诊断开关，但它们都要
  配合 `GLANCEASY_STATS=1`、`GLANCEASY_PROF=1`（`frag_tex` 还要 `GLANCEASY_JIT_PROF=1` 且 JIT 编译时就读到）才打得全。

## 17. 纹理采样热路径：SSE2 定点双线性 + per-unit 查询快照 + 简单 2D 短路

§16 的拆账指出 `frag_tex = 111ms / 654k tap ≈ 170ns`。这一节按"每 tap 到底花在哪"逐层剥，
三处改动都落在 `deps/glanceasy`，全部有编译开关或纯数值近似，无新 env 依赖。

### 17.1 `BilinearRgba8` 的 SSE2 定点实现

NEON 分支原来是"解包成 4 路 float 再插值"；x86 侧只有标量。新增
`#elif GLANCEASY_HAVE_SSE2` 分支：4 个 RGBA8 texel 用 `_mm_unpacklo_epi8` 解包成 4 条 16 位 lane，
权重取 `(fx * 256 + 0.5)` 的整数近似，两级各做 `mullo + add + srli 8`，最后一次
`cvtepi32_ps + mul(1/255)` 落到 `out[4]`。误差 ≤ 1/256 LSB，肉眼不可见，且比标量少
16 次 float 解包 + 12 次 float 乘加。

- 纯标量配置（`GLANCEASY_HAVE_SSE2` 未定义）编译验证过：`g++ -fsyntax-only -DGLANCEASY_NO_SIMD=1` 通过；
- 效果：columns 的 `frag_tex` 111 → 103.5ms，整页 285 → 271ms。

### 17.2 每 tap 的 2~4 次 handle 查表

`JitTexture` 每个 tap 都要问两次采样器状态：`NeedsImplicitLod(unit)` 与 `Size(unit, size)`。
两者的实现各自做 2~4 次 `context_->textures.Get(handle)`（handle→Texture 的哈希查表），
并且 `NeedsImplicitLod` 里还带一个**每调用都会构造一次**的 `CachedTexture2D`（内含 14 个指针的
mip 表，构造即清零 100+ 字节）。

改法：

1. `Pipeline` 增加 `unit_size_[units][3]`、`unit_needs_lod_[units]`、`unit_min_filter_[units]` 三张
   per-unit 快照，在 `CacheTextureBindings()` 末尾由新的 `RefreshUnitQueries()` 一次性填好
   （查表顺序保持原样：2D_ARRAY → 3D → 2D → CUBE）；
2. `Size()` / `NeedsImplicitLod()` / `MinFilter()` 三个热点查询改成读数组；
3. `Sample2D` / `Sample2DFastLod` 里那份 `CachedTexture2D dynamic_cache` 改成
   `std::optional<CachedTexture2D>` + `emplace`，只在缓存缺失（每 draw 首次）时才构造。

效果：`frag_tex` 103.5 → 102.3ms，columns 271 → 266ms。**如实说，这一项远小于预期**：
说明每 tap 的成本并不在"查询纹理"上，而是在采样函数本体与 JIT↔C 的那次调用上。

### 17.3 `JitTexture` 的简单 2D 短路

`JitTexture` 是每 tap 一次 C 调用，进来后要过一整棵类型树：投影判断、`kTexture2DProj`、
base 类型 → cube/volume/array/shadow2d/shadow_cube/shadow_array、explicit_lod……最热的
`texture2D(sampler2D, vec2)` 恰好要走完这十几条分支才到采样。

编译期在 `JitTextureCall` 上加 `simple_2d`（`kTexture2D && 2 个参数 && 第一个是 kSampler2D &&
coord_offset >= 0`），运行时进函数后第一条分支就判它：直接算两分量隐式 LOD（`Size` 读快照、
`fastmath::Log2`），然后 `Sample2DFastLod`，命中即 return，失败再落回通用树。通用树完全不动，
所以未命中时的行为与改前逐位一致。

效果：columns 266 → 254ms（`frag_tex` 未再单独计时，整页 -4.5%），aquarium 467ms 稳定。

### 17.4 本节汇总（1280×720，`GLANCEASY_PIXEL_BUDGET=230400`）

| 页面 | §16 结束 | 本节结束 |
| --- | --- | --- |
| columns | 285ms | **254ms** |
| aquarium | 527ms | **467ms** |
| dynamic-cubemap | 147ms | 139ms |
| blob | 93ms | 92ms |
| electricflower | 529ms | 459ms |
| field | 266ms | 282ms（噪声） |

`glanceasy_unittests` 183/79、`glanceasy_visual_tests` 15/1，与基线一致；columns / dcube 截图
与改动前同相位对照无差异。

### 17.5 结论：每 tap 的 150ns 里，采样本体只占小头

三次削下来（170ns → ~150ns），真正省掉的只有十几 ns。把账合起来看：

- 654k tap 里 2/3 是双线性 ×2（三线性）= 8 次 texel 取，SSE2 定点后单次 ~10ns；
- 余下的时间摊在 `JitTexture` 的函数体、隐式 LOD 的 `sqrt/log2`、以及
  **JIT 生成码 → C 函数的调用边界**（参数区拷贝、`out[4]` 回写、不能用寄存器传 vec4）。

所以再往下抠采样分派收益有限。真要继续，只有两条路，都需要先做基础设施：

1. **把 `JitTexture` 内联进 JIT 生成码**（至少简单 2D 那一支），省掉调用边界与参数区；
   代价是要在 sljit 里手写浮点/整数运算序列，且必须同时给 NEON 与 SSE2 两套。
2. **片元级 SIMD（多片元打包）**：一次跑 2/4 个片元的同一段着色器，这是唯一能真正压
   `shader=155ms` 的办法，但要 JIT 支持 SIMD 寄存器与通道洗牌 —— sljit 只有
   `AND/OR/XOR/SHUFFLE`，必须走 `sljit_emit_op_custom` 手写机器码。

两条都属于"平台相关、必须挂 `GLANCEASY_HAVE_NEON/SSE2` 编译开关"的改动，且本机无法验证 ARM 侧。

## 18. RV1106G3 真板验证与逐片元固定开销（2026-11-28）

前 17 节全部是桌面 x64 数据。本节把验证搬到目标板：RV1106G3（单核 Cortex-A7 @1.2GHz、
ARMv7 + NEON + VFPv4，uclibc rootfs，无 gcc/cmake），用 `tools/arm_bench` 这套纯像素级
微基准做交叉编译、出图正确性与性能对照。

### 18.1 交叉工具链：Zig（musl 静态）

板子上没有任何编译器，本机也没有 ARM Linux 工具链（只有裸机 `arm-none-eabi`），所以走
Zig 的 clang 前端 + 自带 libc/libc++：

- 工具：`zig-x86_64-windows-0.17.1`（`zig c++`，目标 `arm-linux-musleabihf`）。
- 获取：单连接只有 ~11–19KB/s，整包 95.7MB 会跑到几小时；改用 **300KB × 16 并发的分片
  波次下载**（`tools/arm_bench/fetch_zig.ps1`，334 块全部落盘后二进制拼接），实测峰值
  ~7.9MB/min。
- 编译：`tools/arm_bench/build_arm.ps1 -Zig <zig.exe>`；`-NoSimd` 变体额外加
  `-DGLANCEASY_NO_SIMD=1`，产物 `arm_bench` / `arm_bench_nosimd`（各 13.3MB 静态 ELF，
  板端 `adb push` 到 `/root/bench` 直接跑，不依赖 uclibc）。
- 参数：`-target arm-linux-musleabihf -mcpu=cortex_a7 -O3 -DNDEBUG
  -DGLANCEASY_ENABLE_JIT=1 -DKHRONOS_STATIC -static -lm`。

第一次交叉编译就抓到一处真实的移植 bug：`glsl_jit.cpp` 里 `JitFastMat4MulVec4` 用了
`float32x4_t`/`vld1q_f32`，而 `#include <arm_neon.h>` 的条件是 `GLANCEASY_HAVE_NEON`——这个宏
定义在 `src/glanceasy_simd.h`，当时却在该 include 之后才被间接包含，于是 ARM 上宏为真、
头文件没进来。修法是先把 `glanceasy_simd.h` 显式包含进来，再判宏。桌面因为宏恒为 0，
一直没暴露。

### 18.2 板端出图正确性

- `arm_bench smoke`：`center=51,102,153,255`、`smoke=ok`，与桌面逐位一致。
- `arm_bench tex`（1024² RGBA8 + `LINEAR_MIPMAP_LINEAR` + `REPEAT`，480×480 全屏四边形）
  在板端写出 PPM，与桌面同参数输出逐像素比对：

| 指标 | 值 |
| --- | --- |
| 差异像素（任一通道不同） | 165865 / 230400 |
| 最大通道差 | **2 LSB** |
| 差 > 2 LSB 的像素 | **0** |
| 平均绝对差 | 0.355 |

差异全部来自桌面 SSE2 定点双线性把权重截到 1/256，而 ARM 走浮点/NEON 权重——属于预期
量化差，不是通道错位或采样错误。`checksum` 也因此不同（桌面 1024516 / 板端 1027857）。

### 18.3 微基准：480×480、每帧 230400 片元（3 次取最小）

| 模式（片元着色器） | 桌面 x64 | RV1106 NEON | RV1106 `-NoSimd` |
| --- | --- | --- | --- |
| `white` 无 varying，常量色 | 13.84ms（60ns/片元） | **346ms（1.50us）** | 348ms |
| `const` 只传 varying vec2 | 13.84ms | 340ms（1.48us） | 343ms |
| `flat` normalize+dot+pow | 26.55ms（115ns） | 471ms（2.04us） | 473ms |
| `tex` 三线性 mip 采样 | 46.66ms（202ns） | **761ms（3.30us）** | 761ms |

结论一：**NEON 与标量在这套工作负载上等价**（差异 < 1%，checksum 完全相同）。向量化不是
瓶颈，也没有引入回归；它继续保留在 `GLANCEASY_HAVE_NEON`/`GLANCEASY_HAVE_SSE2` 开关后面。

结论二：ARM 每片元比桌面慢 16–25 倍。桌面在 1280×720 预算档（230400 片元）跑 239–492ms，
按同片元数线性外推，板端同档位约 **0.76s/帧**量级（列数越多越接近 3.3us/片元）。

### 18.4 每片元的账：固定开销远大于着色器本身

用五个诊断开关做消融（每个开关一次静态读，关闭时不产生代码路径差异）：

- `GLANCEASY_SKIP_INTERP` / `GLANCEASY_SKIP_SHADER` / `GLANCEASY_SKIP_STORE`
- `GLANCEASY_SKIP_FRAG_ENTRY`：只跳过片元阶段的 JIT 入口调用，顶点阶段照常
- `GLANCEASY_PROFILE_SAMPLE`：每 64 个片元取一次 `clock_gettime` 的四段分段计时

先踩到一个坑：`clock_gettime` 在 Cortex-A7 上要数微秒（无 vDSO 路径），逐片元打点会把
白色着色器的 444ms 抬到 660ms+，所以只能用 1/64 采样；即便如此，最终口径仍以消融的
绝对帧时间为主。

`white`（片元里只有一个常量赋值）在 346.6ms/230400 片元（1.50us/片元）时的拆账，三个
开关各自独立测、3 次取最小：

| 段 | 每片元 | 占整帧 | 说明 |
| --- | --- | --- | --- |
| `RunFragment`（含 JIT 入口与输出搬运） | **0.55us** | 37% | JIT 入口本体只占 0.06us，其余是固定层 |
| 光栅/覆盖/批次/深度检查 | 0.56us | 37% | 扫描线区间 + 4 片元批次 |
| varyings 插值 | 0.19us | 12% | `varying_floats_ == 0` 时的纯固定部分 |
| 颜色写回 | 0.21us | 14% | 格式转换 + 混合判定 |

也就是说：**在 A7 上，"把片元送进着色器"这一层（固定层 + 光栅）占了 74%，着色器本身可以
忽略。** 这也解释了 `white` / `const` / `flat` 三个模式为什么几乎一样快。

### 18.5 本轮改动（平台无关，两侧都验证）

1. **`FragmentOutput` 不再类内零初始化**。它原来带 `= {}` 的 320 字节默认初始化，`RunFragment`
   进来又整块清一遍。现在只清 `written[]`（未写的位置不会被读），颜色/整数数组在写入处逐分量
   填满。桌面 white 19.68 → 17.29ms。
2. **纯原生片元快路径** `fragment_jit_fast_`。链接期算清三个前提：没有要恢复的全局
   （`fragment_reset_slots_` 为空）、没有要重建类型的输出数组、不引用任何由
   `PrepareBuiltins` 灌注的内置输入（只查 `builtin_slots` 里的 6 个输入 id，`gl_FragColor`
   属输出不算）。满足时 `RunFragment` 直接组 `JitRunInputs` 调原生入口，跳过 Evaluator
   构造、内置灌注、两段链接期循环；输出搬运抽成 `Program::WriteFragmentOutputs()` 共用。
   不满足时原路径逐字保留。

两侧实测（3 次取最小，checksum 全部不变）：

| | 桌面 white | 桌面 tex | 板端 white | 板端 tex |
| --- | --- | --- | --- | --- |
| 改前 | 19.68ms | 55.80ms | 444ms | 858ms |
| 改后 | **13.84ms** | **46.66ms** | **346ms** | **761ms** |
| 变化 | −30% | −16% | −22% | −11% |

### 18.6 桌面页面回归（1280×720，`GLANCEASY_PIXEL_BUDGET=230400`）

| 页面 | §17 结束 | 本节结束 |
| --- | --- | --- |
| columns | 254ms | **239.5ms** |
| electricflower | 459ms | **424.6ms** |
| field | 282ms | 255ms |
| dynamic-cubemap | 139ms | 138.3ms |
| blob | 92ms | 89.2ms |
| aquarium | 467ms | 492.5ms（抖动区间内） |

`glanceasy_unittests` 183 项 / 79 项失败检查、`glanceasy_visual_tests` 15 例 / 1 例失败，
与基线完全一致；columns 截图（`_fp2_cols.png`）纹理、投影、shadow-map 调试图均正常。

### 18.7 结论与下一步

- 板端已能稳定产出与桌面同构的画面；差异只有 2 LSB 的权重量化。
- 720p 目标档的现实基线：**~0.76s/帧**（230400 片元 × 3.3us）。三线性采样一档的构成约为
  固定层 1.1us（33%）+ 纹理采样 1.7us（52%）+ 着色器数学 0.5us（15%）。
- 下一步优先级（都在"能近似就近似"的框架内）：
  1. **插值降频**：4 片元批次共用一组透视分母与梯度（误差 < 1/4 像素），预期砍掉 0.8us/片元；
  2. **写回路径**：无混合、RGBA8、单输出的直写快路径（现在是通用 `StoreFragmentColor`）；
  3. 纹理采样在 ARM 上仍是 1.3us/片元，若还要压，得按 §17.5 的两条路（JIT 内联或片元级 SIMD），
     都属于必须挂 SIMD 编译开关的改动。

## 19. 改用 Luckfox 官方 SDK 工具链（RV1103/RV1106 的官方口径，2026-11-28）

§18 的板端数字来自 Zig（clang + musl）。RV1106G3 的官方编译器是 Luckfox SDK 里的
`arm-rockchip830-linux-uclibcgnueabihf`（GCC 8.3.0 + uclibc-ng 1.0.31），两者 ABI 不同
（musl vs uclibc、静态 vs 动态），所以本节把同一套 `arm_bench` 用官方工具链重编一遍，
给出"官方口径"的板端数字。

### 19.1 工具链获取（必须在 WSL 的 ext4 里 clone）

工具链只在 Luckfox 的 submodule 仓库里，且是 **Linux ELF**，Windows 不能执行：

```bash
git clone --depth 1 --filter=blob:none --sparse https://gitee.com/LuckfoxTECH/luckfox-pico-tools.git ~/luckfox-tools
cd ~/luckfox-tools && git sparse-checkout set linux/toolchain/arm-rockchip830-linux-uclibcgnueabihf
```

226MB、30s 左右（gitee 比 ziglang.org 快两个数量级）。

**踩坑：在 Windows 上 clone 的同一份工具链是坏的。** git 把 text 类文件按 CRLF 落地、
symlink 退化成内容为目标文件名的 20~160 字节文本文件，于是出现一串互相掩盖的链接错误：

| 症状 | 真因 |
| --- | --- |
| `bin/ld: execvp: No such file or directory` | 内层 `arm-.../bin/ld` 是 154 字节的 `#!/bin/sh` wrapper（真身是 `ld.bfd`） |
| `liblto_plugin.so: error loading plugin: file too short` | 22 字节文本，指向 `liblto_plugin.so.0.0.0` |
| `libstdc++.a / libm.a: file format not recognized` | 前者是指向 sysroot 的文本链接；后者是空归档 `!<arch>` 被写成 `!<arch>\r\n`，LF 变 CRLF 后连归档 magic 都不成立 |

结论：**不要在 Windows 上 clone 这份工具链**，直接在 WSL 里 clone 就能拿到真 symlink + LF，
`bin/ld`、`.so`、`.a` 全部正常。`build_arm_luckfox.sh` 的 `TC` 默认值已改成先找
`$HOME/luckfox-tools`，再退回旧的 `/mnt/c` 路径。

### 19.2 构建

```bash
# WSL 里、仓库根目录
bash tools/arm_bench/build_arm_luckfox.sh          # build/arm_luckfox/arm_bench_luckfox
NOSIMD=1 bash tools/arm_bench/build_arm_luckfox.sh # arm_bench_luckfox_nosimd
```

flags：`-mcpu=cortex-a7 -mfloat-abi=hard -mfpu=neon-vfpv4 -O3 -DNDEBUG
-DGLANCEASY_ENABLE_JIT=1 -DKHRONOS_STATIC`，链接 `-static-libstdc++ -static-libgcc`，
**libc 保持动态**（板端本来就有 `/lib/libc.so.0`）。产物 2.2MB，比 Zig 的 13.3MB 静态 ELF 小很多，
推板更快。

### 19.3 板端结果（480×480，230400 片元/帧，3 次取最小）

| 模式 | 官方 GCC 8.3 + uclibc | 官方 nosimd | Zig clang + musl | §18 记录 |
| --- | --- | --- | --- | --- |
| white | **343.3ms** | 346.6ms | 346ms | 346ms |
| const | **337.3ms** | 340.1ms | 340ms | 340ms |
| flat | **451.4ms** | 453.6ms | 471ms | 471ms |
| tex | **762.5ms** | 766.7ms | 761ms | 761ms |

- 四档 checksum 与 Zig 版**完全一致**（460800 / 772200 / 1387903 / 1027857），说明 JIT 产物与
  浮点路径在两套编译器下逐位等价（唯一差异见下一条）。
- 官方口径比 Zig 版略快（flat −4.2%，white −0.8%，tex 基本持平，属噪声量级）。
- SIMD 开/关在 A7 上仍然等价（<1%），结论与 §18 相同：瓶颈不在 SIMD 内核。
- `smoke` 通过：`center=51,102,153,255`。

### 19.4 两套工具链的画面差异

板端各自导出 tex 场景最后一帧 PPM 逐像素比对：

- 差异像素 **65 / 230400（0.03%）**，最大通道差 **1 LSB**，其余完全相同。

即 clang 与 GCC 8.3 的浮点求值顺序差异只影响万分之三的像素、且仅 1 LSB，**两套工具链的画质
可以认为等价**；对外报数统一用官方 SDK 工具链口径，Zig 保留为快速迭代手段（不需要 WSL）。

### 19.5 部署注意

- 板端 `/root/bench/` 放：`arm_bench_lf`（官方 SIMD 版）、`arm_bench_luckfox_nosimd`、
  `tex.ppm`（Zig 版）、`tex_lf.ppm`（官方版）。
- 二进制动态依赖 uclibc 的 `libc.so.0`，板端原生满足；不要拷到没有这套 ABI 的设备上。
- 换工具链后 §18 的性能结论不变（固定层 ~1.1us + 采样 ~1.7us 仍是主账），
  下一步仍按 §18.7 的三条方向走。

## 20. 片元调用链内联（LTO + 采样钉 noinline，2026-11-28）

### 20.1 先量清楚"固定层"到底花在哪

官方工具链的板端消融（480×480，white 场景，3 次取最小，绝对帧时间）：

| 关掉的东西 | 帧时间 | 相对基线 |
| --- | --- | --- |
| 基线 | 344.7ms | — |
| `GLANCEASY_SKIP_INTERP` | 294.2ms | −45ms（插值 0.195us/片元） |
| `GLANCEASY_SKIP_SHADER` | 229.7ms | −114ms（整段 RunFragment 0.495us） |
| `GLANCEASY_SKIP_STORE` | 293.0ms | −45ms（写回 0.195us） |
| `GLANCEASY_SKIP_FRAG_ENTRY` | 323.3ms | −17ms（只跳 JIT 入口本体 0.074us） |

`SKIP_SHADER` 比 `SKIP_FRAG_ENTRY` 多省 0.42us —— 说明 **JIT 入口本身很便宜，贵的是它外面那层
包装**：`Program::RunFragment` 的开场（清 written/字段）、`JitRunInputs`/`JitRuntime` 两次结构填充、
`WriteFragmentOutputs` 的输出搬运。这三段分别落在 `glsl_eval.cpp`、`glsl_jit.cpp`、`glsl_program.cpp`，
和调用方 `glanceasy_draw.cpp` 不在同一个翻译单元，**没有 LTO 就永远是一个普通函数调用**。

### 20.2 开 LTO（只对 glanceasy 静态库）

`option(WEBGLANCE_GLANCEASY_LTO "..." ON)`：静态库设 `INTERPROCEDURAL_OPTIMIZATION`，
可执行文件补 `target_link_options(-flto)`（否则链接器不调 LTO 插件，库里的内联机会全丢）。

第一次实验（板端，未钉采样）：white 319.8ms（−6.8%）、flat 422.1ms（−6.5%），
**但 tex 792.6ms（+3.9%，反而更慢）**。原因是 LTO 把 `BilinearRgba8` → `SampleTexture2DRgba8MipFast`
→ `Sample2D` 一路内联进了 `ShadeFragment`，A7 只有 32KB L1，纹理代码一进来就把片元循环挤出缓存。

### 20.3 采样入口钉 noinline

新增 `GLANCEASY_NOINLINE`（GCC `__attribute__((noinline))`，其它编译器空），钉在
`Sample2D` / `SampleCube` / `Sample3D` / `Sample2DRgba8Fast` / `Sample2DFastLod` /
`NeedsImplicitLod` / `SampleTexture2DRgba8MipFast` 上。这样 LTO 只内联调度侧的小函数，
采样保持独立代码块。非 LTO 编译时这些函数本来也不会被内联，行为完全不变。

### 20.4 两侧结果（3 次取最小）

| 模式 | 桌面 无 LTO | 桌面 LTO | 板端 无 LTO | 板端 LTO | 板端 LTO（未钉采样） |
| --- | --- | --- | --- | --- | --- |
| white | 13.84ms | **12.93ms** −6.6% | 343.3ms | **322.5ms** −6.1% | 319.8ms |
| const | 13.84ms | **13.02ms** −5.9% | 337.3ms | **322.4ms** −4.4% | 321.6ms |
| flat | 26.55ms | **25.49ms** −4.0% | 451.4ms | **420.9ms** −6.8% | 422.1ms |
| tex | 46.66ms | **45.43ms** −2.6% | 762.5ms | 765.4ms（±0） | 792.6ms **+3.9%** |

纹理档在板端只是回到原点（省下的调用开销被采样代码的寄存器压力吃掉一部分），非纹理档稳定 −4~7%。
checksum 四档全部与改前一致（460800 / 772200 / 1387903 / 1027857）。
板端同一帧 PPM 对比：**只有 1 / 230400 像素差 1 LSB**（某处 1/w 的求值顺序差异），画质等价。

### 20.5 回归

- `glanceasy_unittests` 183 项 / 79 项失败检查、`glanceasy_visual_tests` 15 例 / 1 例失败，
  与基线完全一致。
- 桌面六页（1280×720，`GLANCEASY_PIXEL_BUDGET=230400`，单进程 13s）：

| 页面 | §18 基线 | LTO 第一轮 | LTO 第二轮 |
| --- | --- | --- | --- |
| columns | 239.5ms | 237.9ms | — |
| electricflower | 424.6ms | 409.4ms | — |
| field | 255ms | 274ms | 284.2ms |
| dynamic-cubemap | 138.3ms | 147.3ms | 129.8ms |
| blob | 89.2ms | 95.3ms | 88.1ms |
| aquarium | 492.5ms | 525.1ms | 506.5ms |

  第一轮整体偏高、第二轮回落，幅度都在既有的 ±10% 抖动区间内，看不出系统性变化；
  columns 截图（`_lto_cols.png`）纹理、投影、左下 shadow-map 调试视图均正常，fps=4。

### 20.6 结论

- LTO 把"每片元一次的 JIT 调用包装"从约 0.42us 压掉了一部分，是这一轮唯一稳定的收益来源；
  对手工写代码（非 LTO）的读者来说，热路径仍然是"三个 TU 的函数调用链"，这是结构性的。
- 采样必须保持 noinline，否则纹理档在 A7 上净亏。这条已写进 `glanceasy_common.h` 的注释里。
- 构建代价：`lto-wrapper` 串行 14 个 LTRANS 任务，`glanceasy` 全量重编时间约翻倍；
  `-DWEBGLANCE_GLANCEASY_LTO=OFF` 可退回原状（调试汇编、排查数值差异时用）。
- 板端二进制：`arm_bench_luckfox_lto`（1.78MB，官方工具链 + LTO），
  `arm_bench_luckfox` / `arm_bench_luckfox_nosimd`（2.24MB，无 LTO）。

## 21. 单输出 RGBA8 直写（写回快路径，2026-11-28）

### 21.1 目标

板端消融里写回固定占 0.195us/片元（13%）。`StoreFragmentColor` 每次都要走：
draw buffer → attachment → destination → 整数判定 → 混合分支 → 写掩码合并 → sRGB 判定
→ 逐通道 `FloatToUnorm8` → `PackRgba` → memcpy。绝大多数页面绘制命中"单输出 + RGBA8 +
无混合 + 全写掩码 + 非 sRGB"这一种，这些分支全是白跑。

### 21.2 做法（全部平台无关）

1. `Pipeline::Prepare()` 里一次算清 `fast_color_store_`：单 draw buffer 且是
   `GL_COLOR_ATTACHMENT0`、颜色附件非空、非整数、非 sRGB、非 MSAA、无混合、四个写掩码全开。
2. `Program` 链接期算出 `fragment_single_color_output_`：`fragment_outputs_` 只有一个、
   4 分量、`BaseType::kFloat` 时记下 location，否则 -1；公开读接口
   `FragmentSingleColorOutput()`。
3. `ShadeFragment` 末尾：命中快路径时直接
   `PackRgba(FloatToUnorm8(c[0..3]))` + `memcpy(colors[0]+pixel*4, 4)`，
   跳过 outputs 表遍历与整个 `StoreFragmentColor`；不命中仍走原分支（多重采样、混合、
   sRGB、整数附件、写掩码、`GLANCEASY_SKIP_STORE` 都自动落回）。

舍入用的是和通用路径同一套 `FloatToUnorm8`/`PackRgba`，所以**逐位等价**：
四档 checksum 全部不变（460800 / 772200 / 1387903 / 1027857）。

### 21.3 两侧结果（3 次取最小）

| 模式 | 桌面 no-LTO | 桌面 +LTO | 桌面 +LTO+直写 | 板端 no-LTO | 板端 +LTO | 板端 +LTO+直写 |
| --- | --- | --- | --- | --- | --- | --- |
| white | 13.84ms | 12.93ms | **11.72ms** | 343.3ms | 322.5ms | **291.5ms** |
| const | 13.84ms | 13.02ms | **11.81ms** | 337.3ms | 322.4ms | **288.0ms** |
| flat | 26.55ms | 25.49ms | **24.36ms** | 451.4ms | 420.9ms | **393.9ms** |
| tex | 46.66ms | 45.43ms | **43.65ms** | 762.5ms | 765.4ms | **756.0ms** |

累计（相对 §18 基线）：桌面 white −15.3%、const −14.7%、flat −8.3%、tex −6.4%；
板端 white −15.1%、const −14.6%、flat −12.7%、tex −0.9%。

写回这一刀在非纹理档最明显（每片元 ~0.06~0.07us）；纹理档被采样吃掉，只剩 1~2%。

非 LTO 分支也重编验证过（`-DWEBGLANCE_GLANCEASY_LTO=OFF` 的等价 ARM 构建）：
white 318.1ms（相对基线 −7.3%）、const 310.6ms（−7.9%），flat/tex 单次抖动较大
（466~525ms / 777~784ms，属板子负载噪声），所以对外口径统一用 LTO+直写那一列。

### 21.4 回归

- `glanceasy_unittests` 183 / 79、`glanceasy_visual_tests` 15 / 1，与基线一致。
- 桌面六页（1280×720，`GLANCEASY_PIXEL_BUDGET=230400`）：

| 页面 | §18 基线 | 本轮（LTO + 直写） |
| --- | --- | --- |
| columns | 239.5ms | **234.4ms** |
| electricflower | 424.6ms | **397.7ms** |
| field | 255ms | 259.4ms |
| dynamic-cubemap | 138.3ms | 137.9ms |
| blob | 89.2ms | 92.0ms |
| aquarium | 492.5ms | 502.0ms |

  field / blob / aquarium 的 +2~4% 落在既有的 ±10% 抖动带内；columns 截图
  `_fs_cols.png` 与上一轮逐视图一致（纹理、投影、左下 shadow-map 调试图），fps=4。
- 板端二进制：`arm_bench_lto3`（官方工具链 + LTO + 直写），与 `arm_bench_lto2` 对比用。

## 22. 三线性降成"最近一级 mip"（2026-11-28）

### 22.1 动机

板端采样占 52%，其中绝大多数页面用 `GL_LINEAR_MIPMAP_LINEAR`：两级 bilinear = 8 个 texel，
每 texel 还要做 4 次 wrap/寻址。既然方针是"能近似就近似"，mip 之间的线性混合只在交界过渡带
可见，噪声纹理上几乎看不出来，直接取最近一级 mip 就能把 texel 数减半。

### 22.2 做法（平台无关，默认开，可退回）

`SampleTexture2DRgba8MipFast` 里：

- `mip_linear && !blend_mips` 时按 `FastFloor(level + 0.5)` 取最近一级，跳过第二级 bilinear 与混合；
- `GLANCEASY_FULL_TRILINEAR=1` 恢复严格三线性（对照/取证用）。

只影响 RGBA8 mip 快采样这条路径；通用 `SampleTexture2D`、cube、convolution 都没动。

### 22.3 数字

| | 桌面 tex（严格三线性） | 桌面 tex（单 mip） | 板端 tex（严格三线性） | 板端 tex（单 mip） |
| --- | --- | --- | --- | --- |
| 帧时间 | 43.84ms | **41.77ms**（−4.8%） | 756.0ms | **689.7ms**（−8.8%） |
| checksum | 1024516 | 1021387（预期变化） | 1027857 | 1024792 |

`GLANCEASY_FULL_TRILINEAR=1` 在桌面重跑能精确回到 1024516 / 43.84ms，确认开关双向有效。
white / flat 不受影响（无 mip 采样）。累计相对 §18 基线：板端 tex −9.6%、white −15.4%。

### 22.4 回归与观感

- 单测/视觉测试与基线一致：183 / 79、15 / 1。
- columns 截图 `_mip_cols.png`：沙地、石柱、投影、左下 shadow-map 调试视图均正常，**看不到 mip 交界**
  （fps 从 4 升到 5）。
- 桌面六页：columns **224.5ms**、electricflower 398.7、field 279.7（首轮 390.6ms/16 帧是启动抖动，
  第二轮回落到 279.7）、dynamic-cubemap 132.2、blob 88.7、aquarium 507.2。
- 板端二进制：`arm_bench_lto4`（LTO + 直写 + 单 mip）。

## 23. 两处"看起来该赢"的片元微优化都被真板否掉（2026-11-28）

本节记录的是**负结果**：两个改动在桌面侧几乎中性、在板端侧明显变慢，全部回退。
保留它们的价值在于，后面再有人想往这两个方向走，能直接看到实测原因。

### 23.1 顶点 1/w 预存（片元里省 3 次除法）

思路：`ProjectVertices` 本来就要按 w 投影，顺手把 `1/w` 存进 `screen_.w`（这个字段光栅器
从不读，等于白捡一个存储位），片元插值里的 `bary/w`、`g/w` 就全变成乘法。A7 没有硬件浮点
除法，一次约 20 周期，按道理该赚。

实测（checksum 全部不变，说明数值等价）：

| | 桌面 white | 桌面 flat | 桌面 tex | 板端 white | 板端 flat | 板端 tex |
| --- | --- | --- | --- | --- | --- | --- |
| 基线 | 11.7ms | 24.5ms | 41.7ms | 290ms | 403~447ms | 704~715ms |
| 1/w 预存 | 11.9~12.5ms | 24.6~25.4ms | 42.0~42.3ms | 290~295ms | 408~420ms | 679~711ms |

两边都没赚，板端 flat 还稳定慢 3~5%。原因：x86 上 SSE 的 `divss` 只有 ~10 周期且能和
循环流水重叠，省下来看不见；A7 上一次除法确实贵，但换成三次 `screen_` 读（和 `clip_` 不在
同一条缓存行）后没占便宜，反而多了一次访存和一个活跃寄存器。

回退方式：`ProjectVertices` 恢复三次 `/ w`，`screen_[i].w = w` 照旧，`Interpolate` 恢复
`bary / w0..2`、`g / w0..2`。`glanceasy_raster.h` 里那两行解释 `screen_.w` 含义的注释一并删掉。

### 23.2 varyings 的 4 车道向量化插值

思路：`Interpolate` 的内层是 `out[i] = (v0[i]*b0 + v1[i]*b1 + v2[i]*b2) * scale`，天然适合
4 车道。按"平台相关一定要加编译开关"的规矩，走 `glanceasy_simd.h` 的
`GLANCEASY_HAVE_NEON / GLANCEASY_HAVE_SSE2`（`-DGLANCEASY_NO_SIMD=1` 时退回标量），并且只在
`flat_varying_ranges_` 为空时启用（没有逐分量掩码，不用 blend）。

实测（checksum 同样全部不变）：

| | 桌面 white | 桌面 const | 桌面 flat | 桌面 tex | 板端 white | 板端 flat | 板端 tex |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 基线 | 11.7ms | 11.7~11.9ms | 24.5ms | 41.7ms | 290ms | 403~447ms | 704~715ms |
| 4 车道 | 12.2~12.8ms | 12.5~15.4ms | 25.1ms | 43.1~43.7ms | 291~293ms | 402~420ms | 710~743ms |

桌面全线慢 3~10%，板端也没赢。原因两条：

- 桌面侧 GCC 在 `-O2` 的 very-cheap 向量化模型下本来就已把这段自量化了，手工 SSE 只是多了一层
  `InterpolateVaryings` 调用和一次分支；
- A7 的 NEON 单元对「标量→向量广播」（`vdupq_n_f32`）有额外搬运开销，而实际 varyings 宽度经常
  只有 4~8 个 float（flat 13 slots 里真正要插值的不到 8 个），向量化收益抵不过 3 条 `vld1q`
  + 1 条 `vst1q` 的固定成本，还会把 `Interpolate` 的寄存器压力顶上去。

结论：**在 A7 这类小核上，varyings 宽度太小，4 车道 SIMD 不值得**；要走 SIMD 只能是"4 个片元
一起着色"（quad shading），让向量化摊到整个片元程序上，而不是只摊到插值这 8 个 float。

### 23.3 回退后的板端消融（最新口径）

回退完成后重测（`arm_bench_base2`，white，480×480，10 帧，per_frame=293.2ms）：

| 项 | 关掉后省下的时间 | 每片元 | 占比 |
| --- | --- | --- | --- |
| varyings 插值（`GLANCEASY_SKIP_INTERP=1`） | 46.8ms | 0.203us | 16% |
| 片元着色（`GLANCEASY_SKIP_SHADER=1`） | 103.0ms | 0.447us | 35% |
| 颜色写回（`GLANCEASY_SKIP_STORE=1`） | 22.6ms | 0.098us | 7.7% |
| JIT 入口（`GLANCEASY_SKIP_FRAG_ENTRY=1`） | 22.7ms | 0.098us | 7.7% |
| 其余（光栅/批次/深度/循环） | 98ms | 0.425us | 33% |

对比 §18 的消融（当时 RunFragment 0.55us 占 37%、光栅 0.56us 占 37%、插值 0.19us 占 12%、
写回 0.21us 占 14%）：写回从 0.21 降到 0.098（§21 直写生效），入口从 0.06 涨到 0.098（口径差异，
采样点不同），插值和光栅基本没动。**剩下能动的只有两块**：片元程序本体（0.447us）和光栅/批次
（0.425us）。

### 23.4 今天的板端数字（同一颗板，跑热后）

`arm_bench_base2`，3 次取最小、10 帧：white **290.8ms**、const **288.3ms**、flat **403.1ms**、
tex **704.1ms**（tex checksum 1024792）。与 §22 记录的 290.4 / 288.0 / 393.9 / 689.7 相比，
white/const 持平，flat/tex 上浮 2~2.5% —— 是板子连续跑了两小时后整体跑热的漂移，checksum
与同帧 PPM 都没变。以后跨节比较板端数字，要么同一批次测，要么把这一档热漂移算进去。

### 23.5 结论与下一步候选

1. **片元程序本体**：white 这种纯常量着色器也要 0.447us，说明贵的不在着色器表达式，而在
   `RunFragment` 每次的 `written[]` 清理、`JitRunInputs`/`JitRuntime` 两份填充、`WriteFragmentOutputs`
   搬运。可做的是"链接期常量折叠"：片段着色器完全不引用 varying/uniform/sampler 时，把输出
   预计算成一个常量 `FragmentOutput`，每片元只做一次拷贝。注意这是**着色器属性**层面的通用优化，
   不是"按页面特征开小灶"。
2. **光栅/批次**：把三角形级常量（3 个顶点索引、provoking、6 个 dbary 分量）从每片元的
   `Fragment` 里搬到 `FragmentSink::SetTriangleConstants()`，每片元少写 10 个 float/int，
   插值侧也少 10 次从 `Fragment` 读。这块是所有平台通用的改法，不需要编译开关。
3. **四片元 SIMD 着色**：唯一能真正改变量级的方案，但要把 JIT 生成改成 4 lane 版本，属于大工程，
   必须先立编译开关和 fallback。

## 24. 三角形级常量从 Fragment 里搬出去（2026-11-28）

### 24.1 动机

§23.3 的消融显示"其余（光栅/批次/深度/循环）"还占 33%（0.425us/片元），而其中每片元都在
重复写同一批常量：3 个重心导数对（6 个 float）、3 个顶点索引、provoking 顶点，共 10 个
float/int；插值侧再把这 10 个值从 `Fragment` 读回去。§23.2 已经证明"只给插值加 SIMD"没意义，
那退一步：先把逐片元重复的常量搬运整个拿掉。

### 24.2 做法（平台无关，不需要编译开关）

- `FragmentSink` 新增 `SetPrimitiveConstants(i0, i1, i2, provoking, db0_dx, db0_dy, db1_dx, db1_dy)`，
  默认空实现（不关心这些常量的 sink 照旧能用）；
- 光栅器在三角形/线段/点开始铺片元之前调用一次：三角形传三条边解出来的重心导数，线段把
  `-dx/L², -dy/L², dx/L², dy/L²` 从逐片元两次除法提升到图元级一次，点传 0；
- `glanceasy::Fragment` 删掉 `dbary / vertex / provoking` 三个字段，只留逐像素字段
  （x/y/depth/sample/sample_dx/dy/bary/point_coord）；
- `Pipeline::Interpolate()` 与 `ShadeFragment()` 改用 `tri_vertex_ / tri_provoking_ / tri_dbary_`
  成员，`SetPrimitiveConstants` 一次写好。

Fragment 从 11 个成员（84 字节）缩到 8 个成员（44 字节），每片元少 10 次常量写入、
插值侧少 10 次读；线段路径额外省掉两次逐片元浮点除法。

### 24.3 数字（同一颗板，交替 A/B，排除热漂移）

| 场景 | 基线（`arm_bench_base2`） | §24 后（`arm_bench_prim`） | 变化 |
| --- | --- | --- | --- |
| white | 291.8 / 290.0ms | **282.2 / 281.8ms** | −3.3% / −2.8% |
| const | 287.3 / 288.2ms | **279.7 / 279.3ms** | −2.6% / −3.1% |
| tex | 703.4 / 711.2ms | **663.6 / 678.0ms** | −5.7% / −4.7% |
| flat | 402.7 / 447.7 / 448.8ms | **385.9 / 418.0 / 385.1ms** | −4% ~ −6%（板子跑热，波动大） |

四档 checksum 全部不变（white 460800 / const 772200 / flat 1387903 / tex 1024792），
即改的是搬运方式、不是数值路径。

桌面同口径：white 11.67~11.84 → **11.55~11.58**、const 11.6~11.9 → **11.5~12.3**、
flat 24.4~24.7 → **24.1~24.4**、tex 41.6~41.8 → **40.7~41.3ms**，checksum 同样全等。

### 24.4 回归与观感

- 单测/视觉测试与基线一致：183 tests / 79 failed、15 cases / 1 failed（02_triangle 是既有失败）。
- 桌面六页（`GLANCEASY_PIXEL_BUDGET=230400`，13s 单进程）：columns **224.9ms**、
  electricflower **386.7**、field **237.8**、dynamic-cubemap **123.9**、blob **87.5**、
  aquarium **450.8**；对 §22 的 224.5 / 398.7 / 279.7 / 132.2 / 88.7 / 507.2，全部持平或更好
  （aquarium −11%、field −15% 均在既有 ±10% 抖动带的上沿之外，属于这轮真实收益）。
- columns 截图 `_prim_cols.png`（1296×759）：沙地/石柱/投影/左下 shadow-map 调试视图正常，fps=5。
- 板端二进制：`arm_bench_prim`（官方工具链 + LTO + 直写 + 单 mip + 图元级常量）。

### 24.5 顺带整理出的两个口径问题

1. 板子连续跑两小时后，flat/tex 会比冷机高 2~5%（checksum 不变）。跨节比较必须同批次交替 A/B，
   单跑一轮容易把热漂移当成优化收益。
2. `SKIP_FRAG_ENTRY` 与 §18 的"JIT 入口"口径不同：它不仅跳过 `entry_()`，还跳过整段反调用，
   所以 0.098us 不能直接和 §18 的 0.06us 对比。
## 25. 纯常量片元着色器：链接期求值 + 逐片元直写（2026-11-28）

### 25.1 动机

§24 之后剩下的最大单项是"片元程序本体"（真实页面 aquarium 里 0.55us/片元，是 bench tex 的
三倍）。但在真实页面里还藏着一类完全不需要跑程序的情形：**片元输出只由常量和内置的无插值量
决定**——没有 varying 输入、没有 uniform、不写深度、不用 discard/导数/FragCoord。这类着色器
（`white` bench 就是最纯粹的一例）每片元的输出对所有像素完全相同，链接期就能算出唯一的
RGBA，运行时只需做一次模板/深度/覆盖判定再写 4 个字节。

### 25.2 判定（`Program::ConstantFragmentOutput()`）

`Link()` 之后新增一个无状态方法：满足以下全部条件才尝试求值——

- `!uses_discard && !uses_frag_depth && !uses_frag_coord && !uses_front_facing &&
  !uses_point_coord && !uses_depth_range && !uses_derivatives && !uses_implicit_lod`
- `uniforms.empty() && uniform_blocks.empty() && varyings.empty()`
- `!fragment_outputs_.empty()`

并且**只看输入内置**：`FragCoord / FrontFacing / PointCoord / SampleId / SampleMaskIn /
DepthRange` 的 `builtin_slots` 必须全部 `< 0`。注意 `gl_FragColor / gl_FragData` 是输出、也占
`builtin_slots`，所以判定不能用"任一 slot ≥ 0 就否决"——最初这么写导致 `white` 永远不命中。

命中后用 `FragmentInput input; input.uniforms = uniform_value(0);` 跑一次 `RunFragment`，
只有 `!discarded && !writes_depth` 才把结果写进 `FragmentOutput`。方法本身不往 `Program` 里存
任何成员（曾经加过 300 字节成员，怀疑改变了 `Program` 的分配尺寸档、把 flat 拖慢，改成无状态
方法后仍慢，见 25.5）。

### 25.3 接线

- `Pipeline` 尾部新增 `has_constant_output_ / constant_program_ / unique_ptr<FragmentOutput>
  constant_output_`。输出用指针而不是内联 300 字节，避免把 `Pipeline` 的 malloc 尺寸档抬高。
- `Prepare()` 里按 program 指针缓存：只在该 program 第一次出现时调用一次
  `ConstantFragmentOutput()`，之后每 draw 只比较一个指针。
- `Shade()` / `ShadeBatch()` 两个派发点：命中就走新函数 `ShadeConstantFragment()`，否则原路。
  `ShadeBatch()` 的常量分支整体提到循环外（整批同一常量输出，不需要逐片元判分支）。
- `ShadeConstantFragment()` 复制了模板测试/`op_fail`、深度测试/`op_depth_fail`、MSAA sample
  coverage + alpha-to-coverage、`op_pass`、深度掩码写，然后命中 `fast_color_store_` 时打包
  4 字节 memcpy，否则退回 `StoreFragmentColor` 循环。
- 打开 `GLANCEASY_DEBUG_JIT=1` 时，`Prepare()` 会对每个被判为常量的 program 打一行
  `[cfrag] program=... constant colour=...`，方便核实命中面。

### 25.4 编译开关

- 编译期 `GLANCEASY_NO_CONSTANT_FRAG`：`glsl_program.h/.cpp` 的方法声明与定义、
  `glanceasy_draw.cpp` 的成员/声明/派发点全部用 `#ifndef` 包起来，关掉后代码整段消失。
- 运行期同名环境变量 `GLANCEASY_NO_CONSTANT_FRAG=1` 也能退回（`Prepare()` 里先查 getenv）。
- 二分期还用过临时宏 `GLANCEASY_NO_CONSTANT_DISPATCH`（只关派发、保留求值），已并入 25.6 的
  排查记录，代码里两个派发点写成 `!defined(NO_CONSTANT_FRAG) && !defined(NO_CONSTANT_DISPATCH)`。

### 25.5 数字

桌面 bench（同一二进制、运行期开关做 A/B，10 帧/档）：

| 场景 | 关（`GLANCEASY_NO_CONSTANT_FRAG=1`） | 开 | 变化 |
| --- | --- | --- | --- |
| white | 13.0~13.1ms | **2.80~2.81ms** | −78% |
| const | 12.7~12.9ms | 13.4~13.5ms | +4~5% |
| flat | 27.5~27.6ms | 28.1~28.3ms | +2% |
| tex | 43.1~43.7ms | 44.2~44.5ms | +2% |

板端（`arm_bench_const9`，同一二进制内 `GLANCEASY_NO_CONSTANT_FRAG` 切换）：

| 场景 | 关 | 开 | 变化 |
| --- | --- | --- | --- |
| white | 312.4ms | **76.6ms** | −75% |
| const | 313.8ms | 311.8ms | −0.6% |
| flat | 424.2ms | 423.0ms | −0.3% |
| tex | 699.4ms | 693.2ms | −0.9% |

四档 checksum 全部不变（white 460800 / const 772200 / flat 1387903 / tex 1024792）。也就是说：
**非常量路径的真实代价在噪声内**（桌面 +2% 来自每次 `Shade`/`ShadeBatch` 的一次布尔判断，
板端连这 2% 都看不到），而常量路径拿到一个量级的收益。

### 25.6 踩过的坑：跨构建 A/B 会骗人

第一版实现是"在 `ShadeFragment` 体内插分支 + 命中时跳过 input 灌注和插值"。用它和
`DEFS=-DGLANCEASY_NO_CONSTANT_FRAG=1` 单独编出的对照二进制比，板端出现 const +12%、flat +10%、
tex +5~8% 的回退。为此做了七轮二分（成员布局、定义位置、无状态方法、`unique_ptr` 输出、只关
派发、给 `RunFragment / ShaderJit::Run / ShadeFragment` 加 `GLANCEASY_HOT_ALIGN` 64 字节对齐），
全部没能恢复。最后用 `GLANCEASY_PROFILE_SAMPLE=1` 才看清：flat 的 `entry/interp/store` 三段
完全不变，只有 `shader` 段 +130ns——而非常量路径根本不会进 `shader` 段之外的常量代码。

结论：**那 +10% 是两个不同二进制的代码布局差异（I-cache/分支预测/函数地址），不是逻辑代价**。
一旦改用"同一二进制 + 运行期开关"做 A/B，回退立刻消失（见 25.5）。后续所有这类"新增一条
快路径"的评估都必须用同二进制 A/B；跨构建比较只能当趋势，不能当结论（§23 已记录 ±2~5%
的同二进制抖动，跨构建可以到 10%）。顺带说明，`GLANCEASY_HOT_ALIGN` 这个宏实测没有改变任何
数字，仅作为平台无关的注释性写法保留在三个热函数上。

### 25.7 真实页面：这一轮没有收益，也没有损失

桌面六页（`GLANCEASY_PIXEL_BUDGET=230400`，13s 单进程，同二进制运行期 A/B）：

| 页面 | 开 | 关 | 备注 |
| --- | --- | --- | --- |
| columns | 261.1ms / 45 帧 | 279.8ms / 42 帧 | 帧数不同，属于页面状态差异 |
| electricflower | 474.8 | 475.4 | 持平 |
| field | 282.7 | 278.6 | 持平 |
| dynamic-cubemap | 147.3 | 147.9 | 持平 |
| blob | 98.6 / 110 帧 | 104.2 / 97 帧 | 同上 |
| aquarium | 551.1 | 553.3 | 持平 |

`GLANCEASY_DEBUG_JIT=1` 跑 columns 时 `[cfrag]` 计数为 **0**：这六个样例页里没有任何一个
片元着色器满足"无 varying、无 uniform"的常量条件（它们至少用 varying 传 uv/法线）。所以这轮
的收益只对"纯常量输出"的着色器成立（典型是纯色填充、清屏替代、纯色 UI 层、固定色调的雾/背景），
对现有样例页是可忽略的 ±5% 噪声。

另外记一条本轮中途的错误读数：更早一版实现曾测出 columns 桌面 112.5ms/109 帧（对 258.7ms/45 帧，
−56%）。那条数字不成立——columns 根本没有常量 program，差异来自页面自身的动画/状态
（同一页面两次启动的帧数就能差一倍），不能作为常量片元的收益记录。

### 25.8 回归与状态

- 单测 183 tests / 79 failed、视觉 15 cases / 1 failed（02_triangle 既有失败），与 §24 一致。
- columns 截图 `_cf_cols.png`（1296×759）：沙地/石柱/投影/左下 shadow-map 调试视图正常，fps=4
  （与 §24 的 fps=5 属同一 ±1 抖动带）。
- 板端二进制：`arm_bench_const9`（官方工具链 + LTO + 直写 + 单 mip + 图元级常量 + 常量片元）。
  对照口径仍用 `arm_bench_noop`（特性全关）与 `arm_bench_prim`（§24 基线）。
- 默认开；要关就 `GLANCEASY_NO_CONSTANT_FRAG=1`（运行期）或
  `DEFS=-DGLANCEASY_NO_CONSTANT_FRAG=1`（编译期，代码整段消失）。

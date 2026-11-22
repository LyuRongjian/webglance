# zcat 渲染分辨率缩放（ZCAT_RSCALE）

目标板 RV1106G3 没有 3D GPU，720p 每帧的瓶颈全是片元着色（解释执行，约 2.1–2.9µs/样本）。
本机制跳过大部分片元、只按 s×s 网格着色，再在读回/合成前把粗糙网格插值铺满整帧。

## 环境变量

- `ZCAT_RSCALE`
  - `0`（默认）：自适应。由 `ZCAT_RS_TARGET` 驱动，逐帧爬升/下降倍率，范围 1..16。
  - `1`：关闭，逐像素着色（保真对照、回归基线用）。
  - `2..16`：固定倍率，s×s 采样一次。
- `ZCAT_RSB`
  - `1`（默认）：读回时双线性插值。
  - `0`：最近邻复制（更快，块状明显）。
- `ZCAT_RS_TARGET`：毫秒，默认 `120`；`0` 表示关闭控制器、退回按画布面积查表的静态档位。

## 语义边界

- 默认帧缓冲和**离屏颜色目标**都参与缩放：场景先渲进 FBO 再 blit 的页面（后处理、bloom、
  electricflower 这类）若只缩主画布，等于完全没缩。
- 每个 `ZFramebuffer` 自带 `rs_step` / `rs_dirty`，记录"这个目标是以多大格子着色的"。
  铺满发生在 `sync_framebuffer_texture()` 之前和 FBO 解绑前，贴图拿到的永远是全分辨率内容。
- 离屏目标的倍率按自身面积设上限（≥1.2M→4、≥300k→3、≥120k→2、其余 1），
  256×256 的立方体面和阴影图不会被 720p 的自适应倍率糊掉。
- 三角形走粗采样；线和点仍逐像素，避免细线被打断。
- 倍率在帧内锁定：`draw_generic` 记下本帧实际用的 s，铺满用它，用完清零，
  控制器的新倍率只从下一帧生效（否则采样网格和着色网格错位，整块内容会塌成纯色）。
- 读回（`glReadPixels` / `zglGetPixels` / `flush()`）时用 `rscale_resolve` 铺满；先取整张采样网格再分离式插值，避免原地写坏采样行。
- `rs_dirty` 保证只在有粗着色发生时补洞，重复 `flush()` 不会反复模糊。
- 控制器以宿主读回为帧边界：前 3 帧跳过（避开着色器编译），之后若帧内着色+光栅时间 > 目标 ×1.2 升一档，< 目标 ×0.55 降一档。
- **饱和保护**：升一档后面积变成 4 倍，但帧时间没降 25% 以上，说明这页的瓶颈不是片元
  （顶点、三角装配、宿主 JS 都算），此时回退到上一档并停止继续爬升，避免白糊一屏。

## 实测（1280×720 窗口 / canvas 1024×576）

`fishtank`（782 三角形，5 个 draw，纯 FS 瓶颈）单帧 tick：

- 倍率 1：2050ms（全分辨率基线，页面 fps 1）
- 倍率 2：539ms
- 倍率 3：246ms
- 倍率 4：149ms
- 倍率 6：82ms（沙地纹理开始变糊，可接受）
- 倍率 8：51ms
- 倍率 12（`ZCAT_RS_TARGET=30` 逼出来的档）：43ms，页面 fps 13，画面明显发软

`ZCAT_PROFILE2` 现在给出 `draw=` 与 `resolve=`、`vs=` 三个分解：720p 默认配置下
fishtank 是 `draw≈85ms / resolve≈1.2ms / vs≈1.4ms`——铺满几乎不收钱，样本数才是成本。

## 全页采样（720p，默认配置，取稳态最后 3 帧平均 tick）

| 页面 | tick |
| --- | --- |
| toon-shading | 117ms |
| spacerocks | 120ms |
| modern-skybox | 136ms |
| fishtank | 146ms |
| blob | 148ms |
| multiple-views | 151ms |
| imagesphere | 162ms |
| vertexcompression | 183ms |
| city | 200ms |
| dynamic-cubemap | 263ms → 292ms（离屏缩放后单次测量波动） |
| columns | 稳态 212ms；首帧 41s 属加载一次性成本 |
| aquarium | 606ms（页面 JS 绑定，缩放无收益） |
| field | 1678ms（绘制只占 19ms，成本在宿主侧） |
| electricflower | 2516ms → **587ms**（44k 三角形，离屏 FBO 缩放生效，触发饱和保护） |
| hdr / caves | 页面本身跑不起来（浮点纹理 / 页面空场景），与缩放无关 |

## 后续

- 片元解释执行仍是主成本，若要再上一个量级需 GLSL → 原生代码（见 `docs/JIT.md`）。
- 饱和保护目前只在"升档"方向生效；顶点主导的页面还没有对应的降成本手段。
- `columns` 首帧 40s、`field` 1.7s 的成本都在 `draw` 之外，需要另开一路 profile。

## 近似与查表（`ZCAT_FASTMATH`，默认开）

精度可以舍，数学函数就不必按 libm 逐位算：`sin/cos/tan/atan` 走 256 项周期表 + 线性插值，
`exp2/log2` 用尾数/指数拆分 + 256 项表（`exp/log/pow` 都归结到几次查表，`pow` 对 0/1/0.5/2 仍有精确快路径），
`inversesqrt` 与 `normalize` 用位技巧倒数开方 + 两次牛顿迭代，`mod` 按 GLSL 规则取除数符号。

实测误差（`build/_fm_check3`）：`sin/cos` 绝对 ≤7.5e-5，`atan` ≤1.4e-6，`exp2` 相对 ≤1e-6，
`pow` 相对 ≤5.7e-6，`log2` 在 1.0 附近相对 ≤1.4e-3，`rsqrt` 相对 ≤4.7e-6。

720p A/B（关/开）：`blob` 129→102ms（`pow`+`normalize` 密集），`fishtank` 103→105ms，
`aquarium` 759→750ms。桌面收益有限是因为解释器的节点分发才是主成本、x86 上 libm 本身很便宜；
这项主要是给 Cortex-A7 用的——那里 `sinf/expf` 走软浮点，一次调用比查一次表贵一个数量级。
## 采样与低分辨率辅助目标

`field` 这类页面真正的时间不在主画布：两趟 256×256 的 9-tap 模糊各要 18 万个样本，
每片元 3.3µs。拆开看是两件事：

1. 每次采样都做一次 `unit -> texture` 的 map 查找。采样器绑定在一帧 draw 内不会变，
   现在改成每 draw 解析一次八个单元进小缓存，取纹理只剩数组下标；纹素寻址在常规区间
   用一次加减代替两次整除取模；双线性混色改成 8 位定点整数（误差 < 1 LSB）。
   同一份 9-tap 模糊 FS 的每片元成本 3324 → 2774ns（离线微基准 2774 → 2582ns），
   其中约 21ns/tap 是采样本身，其余是解释器的节点开销。
2. 小目标原来被面积档位钉在满分辨率（`< 120k` 像素 → 步进 1），所以 256×256 的模糊/
   DOF 缓冲即使整帧已经超时也仍按 65536 个样本着色。档位下限从 120k 降到 40k 后，
   这些小目标跟着自适应步进走。

720p 稳态：`field` 571 → 360ms，`dynamic-cubemap` 292 → 156ms（而且更清楚——帧快了，
控制器能选更细的主通道步进），`fishtank` 102ms 不变。模糊缓冲降一半分辨率在视觉上几乎
看不出差别，反射立方体面仍保持 ≥85×85。

## 平坦 IR（`ZCAT_GLSL_IR`，默认开）

解释器每过一个 AST 节点要付一次递归、一次 `shared_ptr` 解引用、一次 64 字节 `Value` 返回，
量到约 20ns/节点——真正贵的是节点分发，不是数学也不在采样。现在每个表达式在首次求值时
编译成一段直线指令序列（`src/glsl_vm.inc`），跑在 4-float 寄存器堆上，车道数在编译期定死，
执行就是一个 `switch` 循环；函数体是"声明/赋值/表达式"纯直线时整段也一起编译。

三条不变量：

1. **白名单外一律整段回退**。矩阵、结构体、数组、bool/int 结果、用户函数、不认识的内置函数
   都让该表达式（或该函数体）编译失败，那个节点继续走原来的 `eval_expr`/`exec_stmt`。
2. **执行不做投机**。寄存器装载发现运行时类型与编译期车道数不符就中止，由调用方重放整段，
   所以"猜错只掉速度，不会改像素"。
3. **数学与解释器同源**。`sin/cos/exp2/log2/pow/rsqrt/mod` 全走同一个 `fm::` 表，
   `refract/distance` 保留精确 `sqrt`，语料才能逐位对齐。

覆盖面（`ZCAT_GLSL_IR_STATS`）：语料 76/76 表达式与函数体都编译成功；`field` 一帧
162 万次函数体快路径、`bail=0`；`electricflower` 745 万次、0 回退。

离线微基准（同一份 9-tap 模糊 FS，ns/片元）：关 2620 → 开 1342，每 tap 275 → 133ns。
再叠一层编译期窥孔（常量乘法直接进指令 `IR_MULK`、带权采样合成一条 `IR_TEXW`）后
`blur4` 685 → 422ns，`blur9` 1269ns。

### 每 draw 的纹理坐标偏移（`IR_TEXOFF2`）

模糊的每个 tap 都是 `texture2D(s, vec2(v_texCoord.x - k*blurSize.x, ...))`：一半随片元变，
另一半每 draw 才变一次。后半段单独编译成一小段指令，只有在它读的 slot **取值变化**时才重算，
于是 uniform 驱动的偏移每片元只付一次比较；万一被拆出来的那半其实是随片元变的，比较每片元
都会失败，退回的代价就是原本那段算式的代价——这里没有近似，只有缓存。

同一份基准：`blur9` 双线性 1269 → 570ns，`blur4` 422 → 293ns（每 tap 141 → 63ns）。
720p 固定档位 4 的 `field`：IR 关 157ms，IR 开 112 → **100ms**（单次测量 93～107ms）。
`blob`、`dynamic-cubemap` 这类不带偏移的 shader 不受影响。

### 子表达式复用（`ZCAT_GLSL_CSE`，默认开）

指令表里重复得很厉害：每个 tap 都 swizzle 同一个 varying、读同一个 uniform，函数体里几个
语句反复用同一个矩阵。表达式第一次编译出的寄存器会被后来的同一表达式直接引用。

两条规则保证不出错：读**函数体内局部变量**的表达式一律不缓存（局部变量在语句之间会变），
并且任何一次写操作会把它读过的那些 slot 的缓存条目全部作废，复用永不跨过写。

实测（同一个二进制里 `ZCAT_GLSL_CSE=0` 与默认对比）：`blob` 138 → **96ms**，
`field` 固定档位 4 约 95ms 不变（模糊已到采样成本的下限），`city` 在 299～330ms 之间
摆动、看不出区别——这台机器上该页本身的抖动就有 30% 量级。

720p 页面（IR 关 → 开，固定档位 4 消除控制器抖动）：`field` 159 → 112ms，
`blob` 140 → 105ms，`dynamic-cubemap` 168 → 137ms，`fishtank` 108 → 95ms。

## 离屏目标的步进表

`rscale_area_factor` 按目标面积给上限：≥1M px→5、≥250k→4、≥60k→3、≥20k→2。
立方体面例外，钉死在 2：`dynamic-cubemap` 实测 step1 240ms、step2 137ms、step3 160ms，
反射面不是单调曲线——过甜点后每面一次上采样的代价比省的着色更多。

`ZCAT_GENERIC_DEBUG` 的 `draw done` 行现在带 `tgt=WxH rs= auto= box=x0,y0..x1,y1 coarse=`，
用来确认某个 draw 到底有没有走粗着色：`field` 的两趟模糊本来就已经是 1/4 着色，
剩下 110ms 全是"每片元多少钱"，不是样本数问题。
## 每片元的固定开销：按 draw 初始化一次

片元着色器进来时，`init_globals` 要把所有 uniform、attribute、const 全局槽逐个填一遍。
这些值在一次 draw 里是常量，但以前每个样本都重填一次——一个带 16 个 uniform、9 个 varying
的着色器，光这一步就 234ns/片元（解释器侧实测，见 `build\_gbench5.cpp`）。

现在 `GlslProgram` 带一个 draw 边界计数（`glsl_fs_begin_draw`，`draw_generic` /
`draw_generic_prims` 各调一次，`ZCAT_GLSL_PFDBG` 打开时打 `[glsl-pf] on/off`）。
每个 draw 的第一个样本走完整初始化，同 draw 的其余样本只刷新 varying 依赖的部分
（`pf_vary_ops`），并且直接写进槽位，不再经过 `Value` 临时对象。

安全性：只有当函数体**完全编译到 IR** 时才知道它到底写哪些槽位（每条 store 的
`k[0]` 就是槽号）。若写入集合碰上 uniform/attribute/const 槽，或者 const 没有链接期
缓存，就整段退回旧的每样本初始化——`[glsl-pf] off` 会说明原因。
`ZCAT_GLSL_PF=0` 可强制关闭。

实测（`build\_gbench5.cpp`，ns/片元，u=uniform 数、v=varying 数）：

| 配置 | 旧 | 新 |
| --- | --- | --- |
| u0 v0 | 51 | 45 |
| u8 v1 | 109 | 37 |
| u16 v9 | 235 | 63 |

`build\_gbench6.cpp`（带 `if`、因此走树回落的着色器）u16v9 308 → 289，说明树路径没有被牺牲。

页面（720p，固定档位 4，两个二进制同一台机器）：`field` 97～106 → 90～96ms、
`dynamic-cubemap` 110 → 105～108ms、`fishtank` 91 → 89ms、`blob` 105 → 101ms。
默认自适应配置下 `fishtank` 反而读到 141ms，因为省下的时间被控制器换成了更细的渲染档位：
`ZCAT_RS_TARGET` 定在 120ms 时，省下的预算优先买画质，不是买帧率。比帧率请用固定档位。

## 逐车道向量算术（`src\glsl_vm.inc`）

寄存器本来就是 4 个 float（`float regs[IR_MAXREG][4]`），`IR_ADD/SUB/MUL/MOV/NEG/MULK`
以前按标量循环四条车道。现在这些指令用 `__attribute__((vector_size(16)))` 的 `v4f`
一次算完，`regs` 加 `aligned(16)` 保住对齐；`IR_DIV` 仍是标量，因为逐车道的除零保护
要按车道判断。

微基准（`build\_gb4_vec.cpp` 依赖链，ns/片元）：`alu0` 106 → 96、`alu10` 370 → 300、
`alu20` 645 → 518；模糊基准 `blur9` 528 → 520、`blur4` 280 → 276。

页面级**没有收益**（固定档位 4，同一台机器两个二进制）：`electricflower` 269 → 272ms、
`city` 269 → 279～288ms，`field`/`space` 持平。原因在这一节下一段：这两页的片元成本
压在纹理采样上，不在乘加。

## 片元成本归属：`ZCAT_GLSL_IR_OPS`

IR 编好一段函数体后，直方图打印指令构成（`[glsl-ops] n= regs=: op=count ...`）。这是
判断"该优化哪一类指令"的入口，比猜快。

`electricflower` 主着色器 57 条指令：`texw=9 tex2d=2`（即 **11 次纹理采样**）、`add=13`、
`sub=5`、`mulk=4`、`load=4`、`stld=9`、`stst=11`。该页 664ns/片元，按双线性单 tap
约 27～30ns 估，11 个 tap 就是 300～330ns，剩下的大头是 varying/局部变量的读写。

对一个 tap 的结构化瘦身（把 `sample_level_bilinear` 里 4 次 `texel_ptr_lv` 的 wrap/clamp
收成一次邻居解析、两行指针直接算）**实测无收益**：`blur9` 519～542 → 534～578ns，
`blur4` 基本持平。结论是每 tap 的 27ns 已经是访存（纹素跨行、贴图超出 L2）成本，不是
指针算术——继续在这条线上抠指令没有意义，要动就得动纹素带宽。

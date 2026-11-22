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
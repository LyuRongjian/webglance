#ifndef RENDER_OLIVE_H
#define RENDER_OLIVE_H

// Render_olive : Scattered outer interface (pure C)
// Duty boundary (rule R2): This layer only accepts"geometric + colour + text", does not understand DOM, does not understand CSS.
// The pixel format is unified to olive.c original format: 0x AABBGGRR (low bytes are R).
// The byte order in the unit 32 memory on the small end machine is R, G, B, A, which can be delivered directly to SDL
// SDL_PIXELFORMAT_RGBA32 / ABGR8888 Texture.
// render_olive：光栅层对外接口（纯 C）
// 职责边界（规矩 R2）：本层只接受"几何 + 颜色 + 文字"，不理解 DOM、不理解 CSS。
// 像素格式统一为 olive.c 原生格式：0xAABBGGRR（低字节是 R）。
// 小端机器上该 uint32 在内存里的字节顺序就是 R,G,B,A，可直接交给 SDL 的
// SDL_PIXELFORMAT_RGBA32 / ABGR8888 纹理。

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MKE_RGBA(r, g, b, a)                                                    \
    ((uint32_t)((r) & 0xFF) | ((uint32_t)((g) & 0xFF) << 8) |                   \
     ((uint32_t)((b) & 0xFF) << 16) | ((uint32_t)((a) & 0xFF) << 24))

#define MKE_RGB(r, g, b) MKE_RGBA(r, g, b, 255)

typedef struct render_ctx render_ctx_t;
typedef struct render_font render_font_t;
typedef struct render_image render_image_t;

// Round corner: x/ y radius of rx / ry corresponding to CSS border-radius
// 圆角：rx / ry 分别对应 CSS border-radius 的 x/y 半径
typedef struct {
    float rx;
    float ry;
} render_corner;

typedef struct {
    // Character size in pixels
    // 字号（像素）
    int   size;
    // Baseline to Top (positive)
    // 基线到顶部（正）
    int   ascent;
    // Baseline distance to the bottom, positive
    // 基线到底边的距离（正值）
    int   descent;
    // Row height equals ascent plus descent
    // 行高等于 ascent 加 descent
    int   height;
    int   x_height;
    int   ch_width;
    int   draw_spaces;
    float sub_shift;
    float super_shift;
} render_font_metrics;

/* ---------------- 画布 ---------------- */

render_ctx_t *render_create(uint32_t *pixels, int width, int height, int stride_px);
void          render_destroy(render_ctx_t *ctx);

void render_clear(render_ctx_t *ctx, uint32_t color);

// Collar: set_clip / del_clip of litehtml is directly mapped here (rule R5).
// Rounded version for overflow:hidden + border-radius: rectangular border crosses, rounded by floor box
// For independent coverage, multi-layer round corners multiply by layer.
// 裁剪栈：litehtml 的 set_clip / del_clip 直接映射到这里（规矩 R5）。
// 圆角版本用于 overflow:hidden + border-radius：矩形边界求交，圆角按本层盒子
// 独立求覆盖率，多层圆角会逐层相乘。
void render_push_clip(render_ctx_t *ctx, int x, int y, int w, int h);
void render_push_clip_rounded(render_ctx_t *ctx, int x, int y, int w, int h,
                              const render_corner corners[4]);
void render_pop_clip(render_ctx_t *ctx);
// Clear the shear. For the"page level as a whole", see the description in render_olive.c.
// 清空裁剪栈（回到整块画布）。给"页面级整体贴图"用，见 render_olive.c 里的说明。
void render_reset_clip(render_ctx_t *ctx);
// Referral: Read back the pixels (R, G, B, A).
// 调试用：读回画布像素（R,G,B,A）。
int render_debug_get_px(render_ctx_t *ctx, int x, int y, unsigned char out[4]);

/* ---------------- 绘制 ---------------- */

void render_fill_rect(render_ctx_t *ctx, int x, int y, int w, int h, uint32_t color);
void render_fill_rounded_rect(render_ctx_t *ctx, int x, int y, int w, int h,
                              const render_corner corners[4], uint32_t color);
void render_fill_circle(render_ctx_t *ctx, int cx, int cy, int radius, uint32_t color);

// 4-side stand-alone solid line border;sides with zero width skip
// 四边独立的实线边框；线宽为 0 的边跳过
void render_stroke_sides(render_ctx_t *ctx, int x, int y, int w, int h,
                         int left_w, int top_w, int right_w, int bottom_w,
                         uint32_t left_c, uint32_t top_c, uint32_t right_c, uint32_t bottom_c);

// Quadrilateral border with rounded angles: external rounded shape minus inner rounded shapes, upper corner coloured by a more outer side
// (45° tilt line formed when width is equal to CSS solid's metrjoin).
// 带圆角的四边边框：外圆角形状减内圆角形状得到的环带，角上按更靠外的一侧取色
// （等宽时形成 45° 斜接线，与 CSS solid 的 miter join 一致）。
void render_stroke_rounded_borders(render_ctx_t *ctx, int x, int y, int w, int h,
                                   int left_w, int top_w, int right_w, int bottom_w,
                                   const render_corner outer[4],
                                   uint32_t left_c, uint32_t top_c, uint32_t right_c, uint32_t bottom_c);

/* ---------------- 渐变 ---------------- */

// Offset takes 0.1 must be increased.
// offset 取值 0..1，必须递增（litehtml 已经帮我们归一化并补齐首尾）
typedef struct {
    float    offset;
    uint32_t color;
} render_gradient_stop;

// Linear Gradients: (sx,sy)→ (ex,ey) are gradient axes, pixel by projection plugins
// 线性渐变：(sx,sy)→(ex,ey) 为渐变轴，逐像素按投影插值
void render_fill_linear_gradient(render_ctx_t *ctx, int x, int y, int w, int h,
                                 const render_corner corners[4],
                                 float sx, float sy, float ex, float ey,
                                 const render_gradient_stop *stops, int stop_count);

// Radial gradient: ellipse radius rx/ry, t = 0 in centre, t = 1 on ellipse
// 径向渐变：椭圆半径 rx/ry，t=0 在圆心，t=1 落在椭圆上
void render_fill_radial_gradient(render_ctx_t *ctx, int x, int y, int w, int h,
                                 const render_corner corners[4],
                                 float cx, float cy, float rx, float ry,
                                 const render_gradient_stop *stops, int stop_count);

// Cone gradient: start_angle units, 0 degrees upwards and clockwise increases
// 圆锥渐变：start_angle 单位度，0 度朝上、顺时针增大
void render_fill_conic_gradient(render_ctx_t *ctx, int x, int y, int w, int h,
                                const render_corner corners[4],
                                float cx, float cy, float start_angle, float radius,
                                const render_gradient_stop *stops, int stop_count);

/* ---------------- 字体 ---------------- */

// Path is NULL and is automatically searched by an inline candidate list (... / equal / Segoe UI / Aerial)
// path 为 NULL 时按内置候选列表（微软雅黑 / 等线 / Segoe UI / Arial）自动查找
render_font_t *render_font_load(const char *path, int size_px, int bold);
// Phase 25: @font-face memory font. key only for byte caches to weight and logs; bytes must be sfnt
// (woff first in font_face.cpp to sft.) Parsing failed to return NULL, caller returned system fonts.
// 阶段25：@font-face 的内存字体。key 只用于字节缓存去重与日志；bytes 必须是 sfnt
// （woff 先在 font_face.cpp 里解成 sfnt）。解析失败返回 NULL，调用方回落系统字体。
render_font_t *render_font_load_memory(const char *key, const unsigned char *bytes, size_t len, int size_px,
                                       int bold);
void           render_font_free(render_font_t *font);
void           render_font_get_metrics(render_font_t *font, render_font_metrics *out);
int            render_text_width(render_font_t *font, const char *utf8);
// Letter-spacing: width and drawing is calculated by 'chard advance '+spacing 'as negative
// letter-spacing：宽度与绘制都按“字符推进 + spacing”计算，spacing 可为负
int            render_text_width_spacing(render_font_t *font, const char *utf8, float spacing);

// X At the beginning of the line, baseline_y is the baseline (rule R4: caller is responsible for converting"top"into a baseline)
// x 为行首，baseline_y 为基线（规矩 R4：调用方负责把"顶边"换算成基线）
void render_draw_text(render_ctx_t *ctx, render_font_t *font, const char *utf8,
                      int x, int baseline_y, uint32_t color);
void render_draw_text_spaced(render_ctx_t *ctx, render_font_t *font, const char *utf8,
                             int x, int baseline_y, uint32_t color, float spacing);

/* ---------------- 图片 ---------------- */

render_image_t *render_image_load(const char *path);
render_image_t *render_image_load_memory(const unsigned char *bytes, int len, const char *hint);
void            render_image_free(render_image_t *img);
int             render_image_width(render_image_t *img);
int             render_image_height(render_image_t *img);
const unsigned char *render_image_rgba(render_image_t *img);
void            render_draw_image(render_ctx_t *ctx, render_image_t *img,
                                  int x, int y, int w, int h, float opacity);
// Stage 17, part 64: <img> by border-radius.
// The target rectangle of the picture is (x, y, w, h), and the geometry is calculated by the element box (bx, by, bw, bh)+corners;
// Degrades to normal render_draw_image when the colones are NULL.
// 阶段17 第六十四片：<img> 按 border-radius 裁切。
// 图片目标矩形是 (x,y,w,h)，裁切几何按元素盒 (bx,by,bw,bh)+corners 计算；
// corners 为 NULL 时退化为普通 render_draw_image。
void            render_draw_image_rounded(render_ctx_t *ctx, render_image_t *img,
                                          int x, int y, int w, int h, float opacity,
                                          int bx, int by, int bw, int bh,
                                          const render_corner corners[4]);

// Stage 14: Scale a nud RGBA8 bitmap (line priority, stride = iw*4, non-pre-scaling) to the target rectangle.
// Use only <canvas> : pixels canvas_ity output, not known on floor canvas_ity.
// 阶段14：把一块裸 RGBA8 位图（行优先、stride = iw*4、非预乘）缩放着贴进目标矩形。
// 用途只有 <canvas>：像素由 canvas_ity 产出，本层不认识 canvas_ity。
void render_blit_rgba(render_ctx_t *ctx, const unsigned char *rgba, int iw, int ih,
                      int x, int y, int w, int h, float opacity);

/* ---------------- 调试 ---------------- */

// Export frame buffer to PNG (stage acceptance, not formal rendering path)
// 把帧缓冲导出为 PNG（阶段验收用，不参与正式渲染路径）
int render_dump_png(const char *path, const uint32_t *pixels, int width, int height, int stride_px);

#ifdef __cplusplus
}
#endif

#endif /* RENDER_OLIVE_H */

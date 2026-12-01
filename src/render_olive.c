#include "render_olive.h"
#include "image_win.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Olive.c Single file library: realized here (only this one is allowed for full project TU to include it)
// olive.c 单文件库：在这里开实现（全工程只允许这一个 TU 包含它）
#define OLIVEC_IMPLEMENTATION
#include "olive.c"

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

// Stage 17 30: host-screeching entrance for disk.svg images (achieved in svg_host.cpp).
// 阶段17 第三十片：磁盘 .svg 图片的宿主光栅化入口（实现在 svg_host.cpp）。
extern int mini_ele_svg_rasterize_file(const char *path, int max_w, int max_h,
                                       unsigned char **out_rgba, int *out_w, int *out_h);
extern int mini_ele_svg_rasterize_memory(const char *data, int len, int max_w, int max_h,
                                         unsigned char **out_rgba, int *out_w, int *out_h);

/* ------------------------------------------------------------------------- */
// Canvas and cropping helpers
// 画布与裁剪辅助函数
/* ------------------------------------------------------------------------- */

typedef struct {
    // Half-open rectangle interval bounds
    // 半开区间 [x0,x1) [y0,y1)
    int x0, y0, x1, y1;
} recti;

// Rounded angle geometry: x0/y0/x1/y1 is the box boundary, rx/ry is the quadrant radius (0 = top left 1 = top right 2 = bottom right 3 = bottom left)
// 圆角几何：x0/y0/x1/y1 是盒子边界，rx/ry 是四角半径（0=左上 1=右上 2=右下 3=左下）
typedef struct {
    float x0, y0, x1, y1;
    float rx[4], ry[4];
} rr_geom;

#define CLIP_STACK_MAX 32

typedef struct {
    // Rectangle after request with parent
    // 与父级裁剪求交后的矩形
    recti   rect;
    // Whether this layer is rounded
    // 本层是否带圆角
    int     has_rr;
    // Clock angle shape (formulated by original box of the layer)
    // 本层圆角形状（按本层原始盒子构造）
    rr_geom rr;
} clip_entry;

struct render_ctx {
    Olivec_Canvas canvas;
    clip_entry    clip[CLIP_STACK_MAX];
    // The current entry into force is crip[[ clip_top ]
    // 当前生效的是 clip[clip_top]
    int           clip_top;
    // Number of shears with round angles, take a rectangle fast path when 0
    // 带圆角的裁剪层数，0 时走矩形快路径
    int           rounded_depth;
};

static void  rr_geom_build(rr_geom *g, int x, int y, int w, int h, const render_corner corners[4]);
static float rr_coverage(const rr_geom *g, int px, int py);


static recti rect_intersect(recti a, recti b)
{
    recti r;
    r.x0 = a.x0 > b.x0 ? a.x0 : b.x0;
    r.y0 = a.y0 > b.y0 ? a.y0 : b.y0;
    r.x1 = a.x1 < b.x1 ? a.x1 : b.x1;
    r.y1 = a.y1 < b.y1 ? a.y1 : b.y1;
    if(r.x1 < r.x0) r.x1 = r.x0;
    if(r.y1 < r.y0) r.y1 = r.y0;
    return r;
}

render_ctx_t *render_create(uint32_t *pixels, int width, int height, int stride_px)
{
    if(!pixels || width <= 0 || height <= 0)
    {
        fprintf(stderr, "[render] 无效的画布参数 %dx%d\n", width, height);
        return NULL;
    }
    render_ctx_t *ctx = (render_ctx_t *) calloc(1, sizeof(*ctx));
    if(!ctx) return NULL;
    ctx->canvas          = olivec_canvas(pixels, (size_t) width, (size_t) height, (size_t) stride_px);
    ctx->clip[0].rect.x0 = 0;
    ctx->clip[0].rect.y0 = 0;
    ctx->clip[0].rect.x1 = width;
    ctx->clip[0].rect.y1 = height;
    ctx->clip[0].has_rr  = 0;
    ctx->clip_top        = 0;
    ctx->rounded_depth   = 0;
    return ctx;
}

void render_destroy(render_ctx_t *ctx)
{
    free(ctx);
}

// Referral: Read back a pixel on the ctx canvas (RAM R, G, B, A).
// 调试用：读回 ctx 画布上的一个像素（内存序 R,G,B,A）。
int render_debug_get_px(render_ctx_t *ctx, int x, int y, unsigned char out[4])
{
    if(!ctx || !out) return 0;
    if(x < 0 || y < 0 || x >= (int) ctx->canvas.width || y >= (int) ctx->canvas.height) return 0;
    const unsigned char *px = (const unsigned char *) ctx->canvas.pixels +
                              ((size_t) y * (size_t) ctx->canvas.stride + (size_t) x) * 4;
    out[0] = px[0];
    out[1] = px[1];
    out[2] = px[2];
    out[3] = px[3];
    return 1;
}

// Turn the tailor into a whole canvas.
// The overall stickers (canvas bitmap, frame) for the final stages of the page: These drawings are not of any one element
// The box, if you follow the last round of drawing the residual cut (the lidehtml push/pop) will leave one layer as soon as it is unbalanced.
// The stickers will be cut off in the whole piece, in the form of"painted but invisible."
// 把裁剪栈恢复成"整块画布"。
// 用于页面最后阶段的整体贴图（canvas 位图、子帧）：这些绘制不属于任何一个元素的
// 盒子，若沿用上一轮绘制残留的裁剪（litehtml 的 push/pop 一旦不平衡就会留一层），
// 贴图会被整块裁掉，表现为"画了但看不见"。
void render_reset_clip(render_ctx_t *ctx)
{
    if(!ctx) return;
    ctx->clip[0].rect.x0 = 0;
    ctx->clip[0].rect.y0 = 0;
    ctx->clip[0].rect.x1 = (int) ctx->canvas.width;
    ctx->clip[0].rect.y1 = (int) ctx->canvas.height;
    ctx->clip[0].has_rr  = 0;
    ctx->clip_top        = 0;
    ctx->rounded_depth   = 0;
}

void render_clear(render_ctx_t *ctx, uint32_t color)
{
    if(!ctx) return;
    // Olive.c Request the initial alpha not zero, otherwise the mixture will have the result of visual transparency
    // olive.c 要求初始 alpha 非零，否则混合会得到"视觉透明"的结果
    olivec_fill(ctx->canvas, color);
}

static void clip_push(render_ctx_t *ctx, int x, int y, int w, int h, const render_corner *corners)
{
    if(!ctx) return;
    if(ctx->clip_top + 1 >= CLIP_STACK_MAX)
    {
        fprintf(stderr, "[render] 裁剪栈溢出，忽略本次 push\n");
        return;
    }
    recti want = {x, y, x + w, y + h};
    ctx->clip_top++;
    clip_entry *e = &ctx->clip[ctx->clip_top];
    e->rect       = rect_intersect(ctx->clip[ctx->clip_top - 1].rect, want);
    e->has_rr     = 0;
    if(corners)
    {
        for(int i = 0; i < 4; ++i)
            if(corners[i].rx > 0.0f || corners[i].ry > 0.0f) e->has_rr = 1;
    }
    if(e->has_rr)
    {
        rr_geom_build(&e->rr, x, y, w, h, corners);
        ctx->rounded_depth++;
    }
}

void render_push_clip(render_ctx_t *ctx, int x, int y, int w, int h)
{
    clip_push(ctx, x, y, w, h, NULL);
}

void render_push_clip_rounded(render_ctx_t *ctx, int x, int y, int w, int h,
                              const render_corner corners[4])
{
    clip_push(ctx, x, y, w, h, corners);
}

void render_pop_clip(render_ctx_t *ctx)
{
    if(!ctx) return;
    if(ctx->clip_top <= 0)
    {
        fprintf(stderr, "[render] 裁剪栈下溢（del_clip 多于 set_clip）\n");
        return;
    }
    if(ctx->clip[ctx->clip_top].has_rr) ctx->rounded_depth--;
    ctx->clip_top--;
}

static recti ctx_clip_bounds(render_ctx_t *ctx)
{
    recti r = ctx->clip[ctx->clip_top].rect;
    if(r.x0 < 0) r.x0 = 0;
    if(r.y0 < 0) r.y0 = 0;
    if(r.x1 > (int) ctx->canvas.width) r.x1 = (int) ctx->canvas.width;
    if(r.y1 > (int) ctx->canvas.height) r.y1 = (int) ctx->canvas.height;
    if(r.x1 < r.x0) r.x1 = r.x0;
    if(r.y1 < r.y0) r.y1 = r.y0;
    return r;
}

// The current calibration covers pixels; the rectangular layer is ctx_clip_bounds in charge, and this is only the rounded layer.
// Multi-layer round corners multiply the layer by layer: the corner of the parent packaging + the corner of the sub-element is effective simultaneously.
// 当前裁剪栈对像素的覆盖率；矩形层由 ctx_clip_bounds 负责，这里只乘圆角层。
// 多层圆角裁剪会逐层相乘：父容器的圆角 + 子元素的圆角同时生效。
static float ctx_clip_coverage(render_ctx_t *ctx, int x, int y)
{
    if(ctx->rounded_depth <= 0) return 1.0f;
    float cov = 1.0f;
    for(int i = ctx->clip_top; i > 0; --i)
    {
        if(!ctx->clip[i].has_rr) continue;
        float m = rr_coverage(&ctx->clip[i].rr, x, y);
        if(m <= 0.0f) return 0.0f;
        cov *= m;
        if(cov <= 0.0001f) return 0.0f;
    }
    return cov;
}

// Single pixel mix: cov for coverage 0.1 color for 0x AABBGGRR
// 单像素混合：cov 为覆盖率 0..1，color 为 0xAABBGGRR
static void blend_px(render_ctx_t *ctx, int x, int y, uint32_t color, float cov)
{
    if(cov <= 0.0f) return;
    uint32_t src_a = (color >> 24) & 0xFFu;
    if(src_a == 0) return;
    if(cov > 1.0f) cov = 1.0f;
    if(ctx->rounded_depth > 0)
    {
        cov *= ctx_clip_coverage(ctx, x, y);
        if(cov <= 0.0f) return;
    }

    if(src_a == 255u && cov >= 0.996f)
    {
        OLIVEC_PIXEL(ctx->canvas, x, y) = color | 0xFF000000u;
        return;
    }
    uint32_t ea = (uint32_t) (src_a * cov + 0.5f);
    if(ea == 0) return;
    uint32_t c = (color & 0x00FFFFFFu) | (ea << 24);
    olivec_blend_color(&OLIVEC_PIXEL(ctx->canvas, x, y), c);
}

/* ------------------------------------------------------------------------- */
// Draw a solid rectangle fill
// 填充实心矩形
/* ------------------------------------------------------------------------- */

void render_fill_rect(render_ctx_t *ctx, int x, int y, int w, int h, uint32_t color)
{
    if(!ctx || w <= 0 || h <= 0) return;
    recti clip = ctx_clip_bounds(ctx);
    recti want = {x, y, x + w, y + h};
    recti in   = rect_intersect(clip, want);

    for(int py = in.y0; py < in.y1; ++py)
    {
        for(int px = in.x0; px < in.x1; ++px)
        {
            blend_px(ctx, px, py, color, 1.0f);
        }
    }
}

/* ------------------------------------------------------------------------- */
// Antialiased rounded rectangle or circle
// 抗锯齿圆角矩形或圆形
/* ------------------------------------------------------------------------- */

static int rr_inside(const rr_geom *g, float px, float py)
{
    if(px < g->x0 || px >= g->x1 || py < g->y0 || py >= g->y1)
    {
        return 0;
    }
    // Radius of the top-left corner
    // 左上角半径
    if(g->rx[0] > 0.0f && g->ry[0] > 0.0f && px < g->x0 + g->rx[0] && py < g->y0 + g->ry[0])
    {
        float dx = (g->x0 + g->rx[0] - px) / g->rx[0];
        float dy = (g->y0 + g->ry[0] - py) / g->ry[0];
        return (dx * dx + dy * dy) <= 1.0f;
    }
    // Radius of the top-right corner
    // 右上角半径
    if(g->rx[1] > 0.0f && g->ry[1] > 0.0f && px > g->x1 - g->rx[1] && py < g->y0 + g->ry[1])
    {
        float dx = (px - (g->x1 - g->rx[1])) / g->rx[1];
        float dy = (g->y0 + g->ry[1] - py) / g->ry[1];
        return (dx * dx + dy * dy) <= 1.0f;
    }
    // Radius of the bottom-right corner
    // 右下角半径
    if(g->rx[2] > 0.0f && g->ry[2] > 0.0f && px > g->x1 - g->rx[2] && py > g->y1 - g->ry[2])
    {
        float dx = (px - (g->x1 - g->rx[2])) / g->rx[2];
        float dy = (py - (g->y1 - g->ry[2])) / g->ry[2];
        return (dx * dx + dy * dy) <= 1.0f;
    }
    // Radius of the bottom-left corner
    // 左下角半径
    if(g->rx[3] > 0.0f && g->ry[3] > 0.0f && px < g->x0 + g->rx[3] && py > g->y1 - g->ry[3])
    {
        float dx = (g->x0 + g->rx[3] - px) / g->rx[3];
        float dy = (py - (g->y1 - g->ry[3])) / g->ry[3];
        return (dx * dx + dy * dy) <= 1.0f;
    }
    return 1;
}

static float rr_coverage(const rr_geom *g, int px, int py)
{
    float fx = (float) px;
    float fy = (float) py;

    if(fx >= g->x1 || fy >= g->y1 || fx + 1.0f <= g->x0 || fy + 1.0f <= g->y0)
    {
        return 0.0f;
    }

    // Fast Path: The pixels that fall in the middle of a large area must be non-transparent
    // 快速路径：落在中间大块区域的像素一定是不透明的
    if(fx >= g->x0 && fx + 1.0f <= g->x1 && fy >= g->y0 && fy + 1.0f <= g->y1)
    {
        // As long as pixels don't fall in a radius of any corner, they must be covered.
        // 只要像素不落在任何一个角的半径矩形内，就一定是满覆盖
        int in_corner = 0;
        if(g->rx[0] > 0.0f && fx < g->x0 + g->rx[0] && fy < g->y0 + g->ry[0]) in_corner = 1;
        if(g->rx[1] > 0.0f && fx + 1.0f > g->x1 - g->rx[1] && fy < g->y0 + g->ry[1]) in_corner = 1;
        if(g->rx[2] > 0.0f && fx + 1.0f > g->x1 - g->rx[2] && fy + 1.0f > g->y1 - g->ry[2]) in_corner = 1;
        if(g->rx[3] > 0.0f && fx < g->x0 + g->rx[3] && fy + 1.0f > g->y1 - g->ry[3]) in_corner = 1;
        if(!in_corner)
        {
            return 1.0f;
        }
    }

    // Edge pixels use four-by-four supersampling
    // 边缘像素使用 4x4 超采样
    int hit = 0;
    for(int sy = 0; sy < 4; ++sy)
    {
        for(int sx = 0; sx < 4; ++sx)
        {
            hit += rr_inside(g, fx + (sx + 0.5f) * 0.25f, fy + (sy + 0.5f) * 0.25f);
        }
    }
    return (float) hit / 16.0f;
}

// Geometry by rectangular + quadrant radius (radio by CSS rule to within half width/half height)
// 由矩形 + 四角半径构造几何体（半径按 CSS 规则钳到半宽/半高以内）
static void rr_geom_build(rr_geom *g, int x, int y, int w, int h, const render_corner corners[4])
{
    g->x0 = (float) x;
    g->y0 = (float) y;
    g->x1 = (float) (x + w);
    g->y1 = (float) (y + h);

    float half_w = (float) w * 0.5f;
    float half_h = (float) h * 0.5f;
    for(int i = 0; i < 4; ++i)
    {
        float rx = corners ? corners[i].rx : 0.0f;
        float ry = corners ? corners[i].ry : 0.0f;
        if(rx < 0.0f) rx = 0.0f;
        if(ry < 0.0f) ry = 0.0f;
        if(rx > half_w) rx = half_w;
        if(ry > half_h) ry = half_h;
        g->rx[i] = rx;
        g->ry[i] = ry;
    }
}

void render_fill_rounded_rect(render_ctx_t *ctx, int x, int y, int w, int h, const render_corner corners[4],
                              uint32_t color)
{
    if(!ctx || w <= 0 || h <= 0) return;

    rr_geom g;
    rr_geom_build(&g, x, y, w, h, corners);

    recti clip = ctx_clip_bounds(ctx);
    recti want = {x, y, x + w, y + h};
    recti in   = rect_intersect(clip, want);

    for(int py = in.y0; py < in.y1; ++py)
    {
        for(int px = in.x0; px < in.x1; ++px)
        {
            float cov = rr_coverage(&g, px, py);
            if(cov > 0.0f) blend_px(ctx, px, py, color, cov);
        }
    }
}

void render_fill_circle(render_ctx_t *ctx, int cx, int cy, int radius, uint32_t color)
{
    if(radius <= 0) return;
    render_corner c[4];
    float         r = (float) radius;
    for(int i = 0; i < 4; ++i)
    {
        c[i].rx = r;
        c[i].ry = r;
    }
    render_fill_rounded_rect(ctx, cx - radius, cy - radius, radius * 2, radius * 2, c, color);
}

/* ------------------------------------------------------------------------- */
// Draw the element border
// 绘制元素边框
/* ------------------------------------------------------------------------- */

void render_stroke_sides(render_ctx_t *ctx, int x, int y, int w, int h, int left_w, int top_w, int right_w,
                         int bottom_w, uint32_t left_c, uint32_t top_c, uint32_t right_c, uint32_t bottom_c)
{
    if(!ctx || w <= 0 || h <= 0) return;

    if(top_w > 0) render_fill_rect(ctx, x, y, w, top_w, top_c);
    if(bottom_w > 0) render_fill_rect(ctx, x, y + h - bottom_w, w, bottom_w, bottom_c);
    if(left_w > 0) render_fill_rect(ctx, x, y + top_w, left_w, h - top_w - bottom_w, left_c);
    if(right_w > 0) render_fill_rect(ctx, x + w - right_w, y + top_w, right_w, h - top_w - bottom_w, right_c);
}

/* ------------------------------------------------------------------------- */
// Four Borders with Rounded Corners
// 带圆角的四边边框
/* ------------------------------------------------------------------------- */

// Practice: Consider the border as a ring with an"outside rounded shape minus the inner rounded shape".
// The inner radius is by the CSS rule = max (0, external radius - corresponding to the width of the edge), each of the four corners is independent.
// Colors are determined by which pixels are placed in the ring on which side; on the corner are two overlapping areas, to take the outside. Side
// (As long as they are wide, they form a 45° tilt line, which is consistent with CSS solid's metrjoin).
// 做法：把边框看成"外圆角形状减去内圆角形状"的环带。
// 内半径按 CSS 规则 = max(0, 外半径 - 对应边宽)，四角各自独立。
// 颜色按像素落在哪条边的环带内决定；角上是两条边重叠区，取更靠外的那侧
// （等宽时正好形成 45° 斜接线，与 CSS solid 的 miter join 一致）。
void render_stroke_rounded_borders(render_ctx_t *ctx, int x, int y, int w, int h, int left_w, int top_w,
                                   int right_w, int bottom_w, const render_corner outer[4], uint32_t left_c,
                                   uint32_t top_c, uint32_t right_c, uint32_t bottom_c)
{
    if(!ctx || w <= 0 || h <= 0) return;

    rr_geom g_out;
    rr_geom_build(&g_out, x, y, w, h, outer);

    render_corner inner_c[4];
    int           ix = x + left_w;
    int           iy = y + top_w;
    int           iw = w - left_w - right_w;
    int           ih = h - top_w - bottom_w;
    if(iw < 0) iw = 0;
    if(ih < 0) ih = 0;

    for(int i = 0; i < 4; ++i)
    {
        float dx = (i == 0 || i == 3) ? (float) left_w : (float) right_w;
        float dy = (i == 0 || i == 1) ? (float) top_w : (float) bottom_w;
        inner_c[i].rx = (outer ? outer[i].rx - dx : 0.0f);
        inner_c[i].ry = (outer ? outer[i].ry - dy : 0.0f);
    }

    rr_geom g_in;
    rr_geom_build(&g_in, ix, iy, iw, ih, inner_c);

    recti clip = ctx_clip_bounds(ctx);
    recti want = {x, y, x + w, y + h};
    recti in   = rect_intersect(clip, want);
    if(in.x0 >= in.x1 || in.y0 >= in.y1) return;

    for(int py = in.y0; py < in.y1; ++py)
    {
        for(int px = in.x0; px < in.x1; ++px)
        {
            float cov_out = rr_coverage(&g_out, px, py);
            if(cov_out <= 0.0f) continue;

            float cov_in = (iw > 0 && ih > 0) ? rr_coverage(&g_in, px, py) : 0.0f;
            float ring   = cov_out - cov_in;
            if(ring <= 0.002f) continue;
            if(ring > 1.0f) ring = 1.0f;

            float cx = (float) px + 0.5f;
            float cy = (float) py + 0.5f;
            float dL = cx - (float) x;
            float dT = cy - (float) y;
            float dR = (float) (x + w) - cx;
            float dB = (float) (y + h) - cy;

            int is_left   = (left_w > 0) && (dL <= (float) left_w);
            int is_top    = (top_w > 0) && (dT <= (float) top_w);
            int is_right  = (right_w > 0) && (dR <= (float) right_w);
            int is_bottom = (bottom_w > 0) && (dB <= (float) bottom_w);

            uint32_t col;
            if(is_left && is_top)
            {
                col = (dL <= dT) ? left_c : top_c;
            } else if(is_top && is_right)
            {
                col = (dT <= dR) ? top_c : right_c;
            } else if(is_right && is_bottom)
            {
                col = (dR <= dB) ? right_c : bottom_c;
            } else if(is_bottom && is_left)
            {
                col = (dB <= dL) ? bottom_c : left_c;
            } else if(is_left)
            {
                col = left_c;
            } else if(is_top)
            {
                col = top_c;
            } else if(is_right)
            {
                col = right_c;
            } else if(is_bottom)
            {
                col = bottom_c;
            } else
            {
                col = top_c;
            }

            blend_px(ctx, px, py, col, ring);
        }
    }
}

/* ------------------------------------------------------------------------- */
// Gradient: Pixels Plugin Plugin (Practical: no more medium approximation)
// 渐变：逐像素插值（规矩：不再用中间色近似）
/* ------------------------------------------------------------------------- */

static uint32_t grad_color_at(const render_gradient_stop *stops, int n, float t)
{
    if(!stops || n <= 0) return 0;
    if(n == 1) return stops[0].color;
    if(t <= stops[0].offset) return stops[0].color;
    if(t >= stops[n - 1].offset) return stops[n - 1].color;

    for(int i = 1; i < n; ++i)
    {
        if(t <= stops[i].offset)
        {
            float o0 = stops[i - 1].offset;
            float o1 = stops[i].offset;
            float f  = (o1 > o0) ? (t - o0) / (o1 - o0) : 0.0f;
            if(f < 0.0f) f = 0.0f;
            if(f > 1.0f) f = 1.0f;

            uint32_t c0 = stops[i - 1].color;
            uint32_t c1 = stops[i].color;
            int      r0 = (int) (c0 & 0xFF), g0 = (int) ((c0 >> 8) & 0xFF);
            int      b0 = (int) ((c0 >> 16) & 0xFF), a0 = (int) ((c0 >> 24) & 0xFF);
            int      r1 = (int) (c1 & 0xFF), g1 = (int) ((c1 >> 8) & 0xFF);
            int      b1 = (int) ((c1 >> 16) & 0xFF), a1 = (int) ((c1 >> 24) & 0xFF);

            int r = (int) (r0 + (r1 - r0) * f + 0.5f);
            int g = (int) (g0 + (g1 - g0) * f + 0.5f);
            int b = (int) (b0 + (b1 - b0) * f + 0.5f);
            int a = (int) (a0 + (a1 - a0) * f + 0.5f);
            return MKE_RGBA(r, g, b, a);
        }
    }
    return stops[n - 1].color;
}

void render_fill_linear_gradient(render_ctx_t *ctx, int x, int y, int w, int h, const render_corner corners[4],
                                 float sx, float sy, float ex, float ey, const render_gradient_stop *stops,
                                 int stop_count)
{
    if(!ctx || w <= 0 || h <= 0 || !stops || stop_count <= 0) return;

    rr_geom g;
    rr_geom_build(&g, x, y, w, h, corners);

    float dx   = ex - sx;
    float dy   = ey - sy;
    float len2 = dx * dx + dy * dy;
    if(len2 <= 0.0001f)
    {
        render_fill_rounded_rect(ctx, x, y, w, h, corners, stops[0].color);
        return;
    }

    recti clip = ctx_clip_bounds(ctx);
    recti want = {x, y, x + w, y + h};
    recti in   = rect_intersect(clip, want);
    if(in.x0 >= in.x1 || in.y0 >= in.y1) return;

    for(int py = in.y0; py < in.y1; ++py)
    {
        float ty0 = (((float) py + 0.5f) - sy) * dy;
        for(int px = in.x0; px < in.x1; ++px)
        {
            float cov = rr_coverage(&g, px, py);
            if(cov <= 0.0f) continue;

            float t = ((((float) px + 0.5f) - sx) * dx + ty0) / len2;
            if(t < 0.0f) t = 0.0f;
            if(t > 1.0f) t = 1.0f;
            blend_px(ctx, px, py, grad_color_at(stops, stop_count, t), cov);
        }
    }
}

void render_fill_radial_gradient(render_ctx_t *ctx, int x, int y, int w, int h, const render_corner corners[4],
                                 float cx, float cy, float rx, float ry, const render_gradient_stop *stops,
                                 int stop_count)
{
    if(!ctx || w <= 0 || h <= 0 || !stops || stop_count <= 0) return;
    if(rx <= 0.0f || ry <= 0.0f)
    {
        render_fill_rounded_rect(ctx, x, y, w, h, corners, stops[0].color);
        return;
    }

    rr_geom g;
    rr_geom_build(&g, x, y, w, h, corners);

    recti clip = ctx_clip_bounds(ctx);
    recti want = {x, y, x + w, y + h};
    recti in   = rect_intersect(clip, want);
    if(in.x0 >= in.x1 || in.y0 >= in.y1) return;

    for(int py = in.y0; py < in.y1; ++py)
    {
        float dy = ((float) py + 0.5f - cy) / ry;
        for(int px = in.x0; px < in.x1; ++px)
        {
            float cov = rr_coverage(&g, px, py);
            if(cov <= 0.0f) continue;

            float dx = ((float) px + 0.5f - cx) / rx;
            float t  = sqrtf(dx * dx + dy * dy);
            if(t > 1.0f) t = 1.0f;
            blend_px(ctx, px, py, grad_color_at(stops, stop_count, t), cov);
        }
    }
}

void render_fill_conic_gradient(render_ctx_t *ctx, int x, int y, int w, int h, const render_corner corners[4],
                                float cx, float cy, float start_angle, float radius,
                                const render_gradient_stop *stops, int stop_count)
{
    if(!ctx || w <= 0 || h <= 0 || !stops || stop_count <= 0) return;
    // Do not currently radius cropping: conic default full background box
    // 目前不做 radius 裁剪：conic 默认铺满整个 background box
    (void) radius;

    rr_geom g;
    rr_geom_build(&g, x, y, w, h, corners);

    recti clip = ctx_clip_bounds(ctx);
    recti want = {x, y, x + w, y + h};
    recti in   = rect_intersect(clip, want);
    if(in.x0 >= in.x1 || in.y0 >= in.y1) return;

    for(int py = in.y0; py < in.y1; ++py)
    {
        for(int px = in.x0; px < in.x1; ++px)
        {
            float cov = rr_coverage(&g, px, py);
            if(cov <= 0.0f) continue;

            float dx = (float) px + 0.5f - cx;
            float dy = (float) py + 0.5f - cy;
            // 0 degrees up, clockwise (screen y down, so use -dy)
            // 0 度朝上、顺时针增大（屏幕 y 向下，所以用 -dy）
            float deg = atan2f(dx, -dy) * (180.0f / 3.14159265358979f);
            if(deg < 0.0f) deg += 360.0f;
            float t = (deg - start_angle) / 360.0f;
            while(t < 0.0f) t += 1.0f;
            while(t >= 1.0f) t -= 1.0f;
            blend_px(ctx, px, py, grad_color_at(stops, stop_count, t), cov);
        }
    }
}

/* ------------------------------------------------------------------------- */
// Font cache and metrics
// 字体缓存与度量
/* ------------------------------------------------------------------------- */

#define ATLAS_W 1024
#define ATLAS_H 1024
// It has to be a two.
// 必须是 2 的幂
#define GLYPH_CACHE_CAP 2048

typedef struct {
    int          cp;
    float        advance;
    // Image Inline Pixmap Size
    // 图集内位图尺寸
    unsigned int gw, gh;
    // Top Left in Atlas
    // 图集内左上角
    unsigned int gx, gy;
    // Relative pent/baseline deviation
    // 相对笔位/基线的偏移
    int          ox, oy;
    int          valid;
} glyph_t;

// Process-level font byte cache: The same font file is read only once in memory and multiple bytes/pages are shared.
// Background: msyh.ttc There is 18.79 MB, and if each word is read separately, two or three words are eaten for nothing 40~60 MB (see ARCHITECTURE.md §8).
// The reference to count to zero is the actual release (R11: ownership is clear, who acquires who release).
// One-way use (R12: only main.c an event cycle) without locking.
// 进程级字体字节缓存：同一个字体文件只读进内存一次，多个字号/页面共享同一份字节。
// 背景：msyh.ttc 有 18.79 MB，若每个字号各读一遍，两三个字号就白吃 40~60 MB（见 ARCHITECTURE.md §8）。
// 引用计数归零才真正释放（R11：所有权明确，谁 acquire 谁 release）。
// 单线程使用（R12：只有 main.c 一个事件循环），不加锁。
typedef struct font_blob {
    // Font paths in actual life, only for logs
    // 实际命中的字体路径，仅用于日志
    char              *path;
    unsigned char     *bytes;
    size_t             size;
    int                refs;
    struct font_blob  *next;
} font_blob;

static font_blob *g_font_blobs = NULL;

struct render_font {
    // Shared font bytes, not owned by the object (acquire/release pair)
    // 共享的字体字节，不归本对象所有（acquire/release 配对）
    font_blob     *blob;
    stbtt_fontinfo info;
    float          scale;
    int            size_px;
    int            bold;
    int            ascent;
    int            descent;
    int            line_gap;
    int            height;
    unsigned char *atlas;
    int            shelf_x, shelf_y, shelf_h;
    glyph_t       *cache[GLYPH_CACHE_CAP];
    // Back font when main font is missing (same/reverse, all in this object)
    // 主字体缺字时的回退字体（同字号/字重，归本对象所有）
    render_font_t *fallback;
};

static int utf8_next(const unsigned char **p)
{
    const unsigned char *s = *p;
    if(!s || *s == 0) return 0;
    int cp = 0;
    if(s[0] < 0x80)
    {
        cp = s[0];
        *p = s + 1;
    } else if((s[0] & 0xE0) == 0xC0)
    {
        cp = ((s[0] & 0x1F) << 6) | (s[1] & 0x3F);
        *p = s + 2;
    } else if((s[0] & 0xF0) == 0xE0)
    {
        cp = ((s[0] & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F);
        *p = s + 3;
    } else if((s[0] & 0xF8) == 0xF0)
    {
        cp = ((s[0] & 0x07) << 18) | ((s[1] & 0x3F) << 12) | ((s[2] & 0x3F) << 6) | (s[3] & 0x3F);
        *p = s + 4;
    } else
    {
        *p = s + 1;
        return 0xFFFD;
    }
    return cp;
}

static unsigned char *read_whole_file(const char *path, size_t *out_size)
{
    FILE *f = fopen(path, "rb");
    if(!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if(sz <= 0)
    {
        fclose(f);
        return NULL;
    }
    unsigned char *buf = (unsigned char *) malloc((size_t) sz);
    if(!buf)
    {
        fclose(f);
        return NULL;
    }
    size_t got = fread(buf, 1, (size_t) sz, f);
    fclose(f);
    if(got != (size_t) sz)
    {
        free(buf);
        return NULL;
    }
    *out_size = got;
    return buf;
}

// Font byte cache: Read only once on the same path and share multiple characters. The citation is zero before release (R11).
// 字体字节缓存：同一路径只读一次，多字号共享。引用计数归零才释放（R11）。
static font_blob *font_blob_acquire(const char *path)
{
    if(!path || !path[0]) return NULL;

    for(font_blob *b = g_font_blobs; b; b = b->next)
    {
        if(strcmp(b->path, path) == 0)
        {
            b->refs++;
            fprintf(stderr, "[font] 复用字体字节 %s（引用 %d，省下 %.2f MB）\n", path, b->refs,
                    (double) b->size / (1024.0 * 1024.0));
            return b;
        }
    }

    size_t         sz    = 0;
    unsigned char *bytes = read_whole_file(path, &sz);
    if(!bytes) return NULL;

    font_blob *b = (font_blob *) calloc(1, sizeof(*b));
    if(!b)
    {
        free(bytes);
        return NULL;
    }
    b->path = (char *) malloc(strlen(path) + 1);
    if(!b->path)
    {
        free(bytes);
        free(b);
        return NULL;
    }
    strcpy(b->path, path);
    b->bytes = bytes;
    b->size  = sz;
    b->refs  = 1;
    b->next  = g_font_blobs;
    g_font_blobs = b;

    fprintf(stderr, "[font] 载入字体字节 %s（%.2f MB，引用 1）\n", path, (double) sz / (1024.0 * 1024.0));
    return b;
}

// Phase 25: @font-face memory font. Bytes are not read from files.
// (key given by the caller, in the form of"face: <family>"), also enter g_font_blobs set of reference counts.
// 阶段25：@font-face 的内存字体。字节不是从文件读的，靠 key 去重
// （key 由调用方给，形如 "face:<family>"），同样进 g_font_blobs 一套引用计数。
static font_blob *font_blob_acquire_mem(const char *key, const unsigned char *bytes, size_t sz)
{
    if(!key || !key[0] || !bytes || sz == 0) return NULL;

    for(font_blob *b = g_font_blobs; b; b = b->next)
    {
        if(strcmp(b->path, key) == 0)
        {
            b->refs++;
            return b;
        }
    }

    font_blob *b = (font_blob *) calloc(1, sizeof(*b));
    if(!b) return NULL;
    b->path = (char *) malloc(strlen(key) + 1);
    if(!b->path)
    {
        free(b);
        return NULL;
    }
    strcpy(b->path, key);
    b->bytes = (unsigned char *) malloc(sz);
    if(!b->bytes)
    {
        free(b->path);
        free(b);
        return NULL;
    }
    memcpy(b->bytes, bytes, sz);
    b->size = sz;
    b->refs = 1;
    b->next = g_font_blobs;
    g_font_blobs = b;

    fprintf(stderr, "[font] 载入 @font-face 字节 %s（%d 字节）\n", key, (int) sz);
    return b;
}

static void font_blob_release(font_blob *b)
{
    if(!b) return;
    if(--b->refs > 0) return;

    font_blob **pp = &g_font_blobs;
    while(*pp && *pp != b) pp = &(*pp)->next;
    if(*pp == b) *pp = b->next;

    free(b->bytes);
    free(b->path);
    free(b);
}

static const char *font_candidates(int bold, int idx)
{
    static const char *regular[] = {"C:/Windows/Fonts/msyh.ttc", "C:/Windows/Fonts/Deng.ttf",
                                    "C:/Windows/Fonts/simhei.ttf", "C:/Windows/Fonts/segoeui.ttf",
                                    "C:/Windows/Fonts/arial.ttf", "assets/fonts/font.ttf", NULL};
    static const char *boldv[]   = {"C:/Windows/Fonts/msyhbd.ttc", "C:/Windows/Fonts/Dengb.ttf",
                                    "C:/Windows/Fonts/segoeuib.ttf", "C:/Windows/Fonts/arialbd.ttf", NULL};
    if(bold)
    {
        int n = 0;
        while(boldv[n]) n++;
        return idx < n ? boldv[idx] : NULL;
    }
    int n = 0;
    while(regular[n]) n++;
    return idx < n ? regular[idx] : NULL;
}

// Create a font object (files shared with @font-face) bytes after sharing
// 有了共享字节之后建一个"某字号某字重"的字体对象（文件与 @font-face 共用）
static render_font_t *font_from_blob(font_blob *blob, const char *label, int size_px, int bold)
{
    if(!blob) return NULL;

    render_font_t *font = (render_font_t *) calloc(1, sizeof(*font));
    if(!font)
    {
        font_blob_release(blob);
        return NULL;
    }
    font->blob    = blob;
    font->size_px = size_px;
    font->bold    = bold;

    int offset = stbtt_GetFontOffsetForIndex(blob->bytes, 0);
    if(offset < 0 || !stbtt_InitFont(&font->info, blob->bytes, offset))
    {
        fprintf(stderr, "[font] 字体解析失败：%s\n", label ? label : "(未知)");
        font_blob_release(blob);
        free(font);
        return NULL;
    }

    font->scale = stbtt_ScaleForPixelHeight(&font->info, (float) size_px);

    int a = 0, d = 0, lg = 0;
    stbtt_GetFontVMetrics(&font->info, &a, &d, &lg);
    font->ascent   = (int) (a * font->scale + 0.5f);
    font->descent  = (int) (-d * font->scale + 0.5f);
    font->line_gap = (int) (lg * font->scale + 0.5f);
    font->height   = font->ascent + font->descent;
    if(font->height <= 0) font->height = size_px;

    font->atlas = (unsigned char *) calloc((size_t) ATLAS_W * ATLAS_H, 1);
    if(!font->atlas)
    {
        font_blob_release(blob);
        free(font);
        return NULL;
    }

    return font;
}

// The main font does not necessarily cover all text:"Latin/ CJK, but no Arabic, Hebrew, etc.
// Revert fonts contain only one object, switching word by word **; no changes to the word family selection for page CSS.
// 主字体不一定覆盖所有文字：微软雅黑有拉丁/CJK，但没有阿拉伯、希伯来等。
// 回退字体只装一个对象，按**缺字**逐字切换；不改变页面 CSS 的字族选择。
static void font_attach_fallback(render_font_t *font, const char *skip)
{
    if(!font || font->fallback) return;
    static const char *kFallbacks[] = {
        // Arabic and Hebrew scripts
        // 阿拉伯文与希伯来文
        "C:\\Windows\\Fonts\\tahoma.ttf",
        // Latin Extended Unicode blocks
        // 拉丁扩展 Unicode 区段
        "C:\\Windows\\Fonts\\segoeui.ttf",
        "C:\\Windows\\Fonts\\arial.ttf",
    };
    for(size_t i = 0; i < sizeof(kFallbacks) / sizeof(kFallbacks[0]); ++i)
    {
        const char *path = kFallbacks[i];
        if(skip && path && strcmp(path, skip) == 0) continue;
        font_blob *blob = font_blob_acquire(path);
        if(!blob) continue;
        render_font_t *fb = font_from_blob(blob, path, font->size_px, font->bold);
        if(fb)
        {
            font->fallback = fb;
            return;
        }
    }
}

static render_font_t *font_for_cp(render_font_t *font, int cp)
{
    if(!font) return NULL;
    if(stbtt_FindGlyphIndex(&font->info, cp)) return font;
    if(font->fallback && stbtt_FindGlyphIndex(&font->fallback->info, cp)) return font->fallback;
    return font;
}

static void glyph_cache_clear(render_font_t *font)
{
    for(int i = 0; i < GLYPH_CACHE_CAP; ++i)
    {
        free(font->cache[i]);
        font->cache[i] = NULL;
    }
}

static glyph_t *glyph_cache_get(render_font_t *font, int cp)
{
    unsigned int h = ((unsigned int) cp * 2654435761u) & (GLYPH_CACHE_CAP - 1);
    for(int probe = 0; probe < 64; ++probe)
    {
        glyph_t *g = font->cache[(h + (unsigned int) probe) & (GLYPH_CACHE_CAP - 1)];
        if(!g) return NULL;
        if(g->cp == cp) return g;
    }
    return NULL;
}

static void glyph_cache_put(render_font_t *font, glyph_t *g)
{
    unsigned int h = ((unsigned int) g->cp * 2654435761u) & (GLYPH_CACHE_CAP - 1);
    for(int probe = 0; probe < 64; ++probe)
    {
        unsigned int slot = (h + (unsigned int) probe) & (GLYPH_CACHE_CAP - 1);
        if(!font->cache[slot])
        {
            font->cache[slot] = g;
            return;
        }
    }
    // Cache is full; discard this entry
    // 缓存已满，丢弃该条目，下次重新烘焙
    free(g);
}

static int atlas_alloc(render_font_t *font, unsigned int gw, unsigned int gh, unsigned int *ax, unsigned int *ay)
{
    if(gw == 0 || gh == 0) return 0;
    if(gw + 1u > ATLAS_W || gh + 1u > ATLAS_H) return 0;

    if(font->shelf_x + (int) gw + 1 > ATLAS_W)
    {
        font->shelf_y += font->shelf_h + 1;
        font->shelf_x = 0;
        font->shelf_h = 0;
    }
    if(font->shelf_y + (int) gh + 1 > ATLAS_H)
    {
        // Atlas depletion: whole reset (UI very rarely in text)
        // 图集耗尽：整体重置（UI 文本量下极少发生）
        memset(font->atlas, 0, (size_t) ATLAS_W * ATLAS_H);
        glyph_cache_clear(font);
        font->shelf_x = 0;
        font->shelf_y = 0;
        font->shelf_h = 0;
    }
    *ax = (unsigned int) font->shelf_x;
    *ay = (unsigned int) font->shelf_y;
    font->shelf_x += (int) gw + 1;
    if((int) gh > font->shelf_h) font->shelf_h = (int) gh;
    return 1;
}

// Take fonts (facing on-site without and entering at Atlas)
// 取字形（缺失就现场烘焙并进图集）
static glyph_t *glyph_get(render_font_t *font, int cp)
{
    glyph_t *cached = glyph_cache_get(font, cp);
    if(cached) return cached;

    int advance = 0, lsb = 0;
    stbtt_GetCodepointHMetrics(&font->info, cp, &advance, &lsb);

    int           bw = 0, bh = 0;
    int           ox = 0, oy = 0;
    unsigned char *bmp = stbtt_GetCodepointBitmap(&font->info, font->scale, font->scale, cp, &bw, &bh, &ox, &oy);

    glyph_t *g  = (glyph_t *) calloc(1, sizeof(*g));
    if(!g)
    {
        if(bmp) stbtt_FreeBitmap(bmp, NULL);
        return NULL;
    }
    g->cp      = cp;
    g->advance = (float) advance * font->scale;
    g->valid   = 1;

    if(bmp && bw > 0 && bh > 0)
    {
        unsigned int ax = 0, ay = 0;
        if(atlas_alloc(font, (unsigned int) bw, (unsigned int) bh, &ax, &ay))
        {
            for(int row = 0; row < bh; ++row)
            {
                memcpy(font->atlas + (size_t) (ay + (unsigned int) row) * ATLAS_W + ax,
                       bmp + (size_t) row * (size_t) bw, (size_t) bw);
            }
            g->gw = (unsigned int) bw;
            g->gh = (unsigned int) bh;
            g->gx = ax;
            g->gy = ay;
            g->ox = ox;
            g->oy = oy;
        }
    }
    if(bmp) stbtt_FreeBitmap(bmp, NULL);

    glyph_cache_put(font, g);
    return g;
}

render_font_t *render_font_load(const char *path, int size_px, int bold)
{
    if(size_px <= 0) size_px = 16;

    font_blob *blob        = NULL;
    char       used[512]   = {0};

    if(path && path[0])
    {
        blob = font_blob_acquire(path);
        if(blob) snprintf(used, sizeof(used), "%s", path);
    }
    if(!blob)
    {
        for(int i = 0;; ++i)
        {
            const char *cand = font_candidates(bold, i);
            if(!cand) break;
            blob = font_blob_acquire(cand);
            if(blob)
            {
                snprintf(used, sizeof(used), "%s", cand);
                break;
            }
        }
    }
    if(!blob)
    {
        fprintf(stderr, "[font] 找不到可用字体（已尝试系统字体与 assets/fonts/font.ttf）\n");
        return NULL;
    }

    render_font_t *font = font_from_blob(blob, used, size_px, bold);
    if(font) font_attach_fallback(font, used);
    return font;
}

// Phase 25: @font-face fonts (bytes from font_face.cpp, not files).
// Key is used only for bytes caches to reset and logs, and it's the sft in memory that really solves.
// 阶段25：@font-face 的字体（字节来自 font_face.cpp，不是文件）。
// key 只用于字节缓存去重与日志，真正解析的是内存里的 sfnt。
render_font_t *render_font_load_memory(const char *key, const unsigned char *bytes, size_t len, int size_px, int bold)
{
    if(size_px <= 0) size_px = 16;
    font_blob *blob = font_blob_acquire_mem(key, bytes, len);
    if(!blob)
    {
        fprintf(stderr, "[font] @font-face 字节缓存失败：%s\n", key ? key : "(null)");
        return NULL;
    }
    render_font_t *font = font_from_blob(blob, key ? key : "font-face", size_px, bold);
    if(font) font_attach_fallback(font, key);
    return font;
}

void render_font_free(render_font_t *font)
{
    if(!font) return;
    render_font_free(font->fallback);
    font->fallback = NULL;
    glyph_cache_clear(font);
    free(font->atlas);
    // It's just that the last user is really free bytes.
    // 只是还引用，最后一个使用者才真正 free 字节
    font_blob_release(font->blob);
    free(font);
}

void render_font_get_metrics(render_font_t *font, render_font_metrics *out)
{
    if(!out) return;
    memset(out, 0, sizeof(*out));
    if(!font) return;
    out->size      = font->size_px;
    out->ascent    = font->ascent;
    out->descent   = font->descent;
    out->height    = font->height;
    out->draw_spaces = 1;

    // X_height / ch_width Measured in actual font
    // x_height / ch_width 用实际字形度量
    glyph_t *x  = glyph_get(font, 'x');
    glyph_t *z  = glyph_get(font, '0');
    out->x_height = x ? (int) (x->gh + 0.5f) : (int) (font->ascent * 0.5f);
    out->ch_width = z ? (int) (z->advance + 0.5f) : (int) (font->size_px * 0.5f);
}

static float text_advance(render_font_t *font, const char *utf8, int *ok, float spacing)
{
    float                pen  = 0.0f;
    int                  prev = 0;
    render_font_t       *prev_font = NULL;
    const unsigned char *p    = (const unsigned char *) utf8;
    while(*p)
    {
        int cp = utf8_next(&p);
        if(!cp) break;
        render_font_t *use = font_for_cp(font, cp);
        if(prev && prev_font == use)
            pen += (float) stbtt_GetCodepointKernAdvance(&use->info, prev, cp) * use->scale;
        glyph_t *g = glyph_get(use, cp);
        if(!g)
        {
            if(ok) *ok = 0;
            pen += spacing;
            prev = cp;
            prev_font = use;
            continue;
        }
        pen += g->advance + spacing;
        prev = cp;
        prev_font = use;
    }
    return pen;
}

int render_text_width(render_font_t *font, const char *utf8)
{
    return render_text_width_spacing(font, utf8, 0.0f);
}

int render_text_width_spacing(render_font_t *font, const char *utf8, float spacing)
{
    if(!font || !utf8) return 0;
    int   ok = 1;
    float w  = text_advance(font, utf8, &ok, spacing);
    if(!ok) fprintf(stderr, "[font] 部分字形缺失，文本宽度可能偏差\n");
    return (int) (w + 0.5f);
}

static void blit_glyph(render_ctx_t *ctx, render_font_t *font, const glyph_t *g, int dst_x, int dst_y,
                       uint32_t color)
{
    if(!g->gw || !g->gh) return;
    recti clip = ctx_clip_bounds(ctx);

    for(unsigned int row = 0; row < g->gh; ++row)
    {
        int py = dst_y + (int) row;
        if(py < clip.y0 || py >= clip.y1) continue;
        const unsigned char *src = font->atlas + (size_t) (g->gy + row) * ATLAS_W + g->gx;
        for(unsigned int col = 0; col < g->gw; ++col)
        {
            int px = dst_x + (int) col;
            if(px < clip.x0 || px >= clip.x1) continue;
            unsigned int a = src[col];
            if(a == 0) continue;
            blend_px(ctx, px, py, color, (float) a / 255.0f);
        }
    }
}

static void draw_text_spaced(render_ctx_t *ctx, render_font_t *font, const char *utf8, int x, int baseline_y,
                             uint32_t color, float spacing)
{
    if(!ctx || !font || !utf8) return;

    float                pen  = (float) x;
    int                  prev = 0;
    render_font_t       *prev_font = NULL;
    const unsigned char *p    = (const unsigned char *) utf8;

    while(*p)
    {
        int cp = utf8_next(&p);
        if(!cp) break;

        render_font_t *use = font_for_cp(font, cp);
        if(prev && prev_font == use)
            pen += (float) stbtt_GetCodepointKernAdvance(&use->info, prev, cp) * use->scale;

        glyph_t *g = glyph_get(use, cp);
        if(g)
        {
            if(g->gw && g->gh)
            {
                blit_glyph(ctx, use, g, (int) floorf(pen + 0.5f) + g->ox, baseline_y + g->oy, color);
            }
            pen += g->advance + spacing;
        } else
        {
            pen += spacing;
        }
        prev = cp;
        prev_font = use;
    }
}

void render_draw_text(render_ctx_t *ctx, render_font_t *font, const char *utf8, int x, int baseline_y,
                      uint32_t color)
{
    draw_text_spaced(ctx, font, utf8, x, baseline_y, color, 0.0f);
}

void render_draw_text_spaced(render_ctx_t *ctx, render_font_t *font, const char *utf8, int x, int baseline_y,
                             uint32_t color, float spacing)
{
    draw_text_spaced(ctx, font, utf8, x, baseline_y, color, spacing);
}

/* ------------------------------------------------------------------------- */
// Draw the decoded picture
// 绘制解码后的图片
/* ------------------------------------------------------------------------- */

struct render_image {
    int            width, height;
    unsigned char *rgba;
    char           path[512];
};

render_image_t *render_image_load(const char *path)
{
    if(!path || !path[0]) return NULL;
    int w = 0, h = 0, comp = 0;
    unsigned char *data = stbi_load(path, &w, &h, &comp, 4);
    if(!data)
    {
        // Stage 17 Thirty: stb_image Unrecognised SVG; handed over to nanosvg rasterization.
        // The extension is judged first, so that every failed picture is not parsed.
        // 阶段17 第三十片：stb_image 不认 SVG；交给 nanosvg 光栅化。
        // 扩展名先判断，避免每个失败图片都去解析一遍。
        const char *dot = strrchr(path, '.');
        int is_svg = dot && (strcmp(dot, ".svg") == 0 || strcmp(dot, ".SVG") == 0);
        if(is_svg)
        {
            unsigned char *rgba = NULL;
            int sw = 0, sh = 0;
            if(mini_ele_svg_rasterize_file(path, 512, 512, &rgba, &sw, &sh) == 0 && rgba && sw > 0 && sh > 0)
            {
                data = rgba;
                w = sw;
                h = sh;
                comp = 4;
            }
        }
    }
    if(!data)
    {
        fprintf(stderr, "[image] 加载失败：%s (%s)\n", path, stbi_failure_reason());
        return NULL;
    }
    render_image_t *img = (render_image_t *) calloc(1, sizeof(*img));
    if(!img)
    {
        stbi_image_free(data);
        return NULL;
    }
    img->width  = w;
    img->height = h;
    img->rgba   = data;
    snprintf(img->path, sizeof(img->path), "%s", path);
    return img;
}

render_image_t *render_image_load_memory(const unsigned char *bytes, int len, const char *hint)
{
    if(!bytes || len <= 0) return NULL;
    int w = 0, h = 0, comp = 0;
    unsigned char *data = stbi_load_from_memory(bytes, len, &w, &h, &comp, 4);
    if(!data)
    {
        // The SVG in Data URI does not have a path, look at the hint first, and see if the first few hundred bytes are <svg>.
        // data URI 里的 SVG 没有路径，先看 hint，再看开头几百字节是不是 <svg>。
        int is_svg = 0;
        if(hint && strstr(hint, "svg")) is_svg = 1;
        if(!is_svg)
        {
            char head[600];
            int  n = len < (int) sizeof(head) - 1 ? len : (int) sizeof(head) - 1;
            memcpy(head, bytes, (size_t) n);
            head[n] = '\0';
            if(strstr(head, "<svg")) is_svg = 1;
        }
        if(is_svg)
        {
            unsigned char *rgba = NULL;
            int sw = 0, sh = 0;
            int rc = mini_ele_svg_rasterize_memory((const char *) bytes, len, 512, 512, &rgba, &sw, &sh);
            if(rc == 0 && rgba && sw > 0 && sh > 0)
            {
                data = rgba;
                w = sw;
                h = sh;
                comp = 4;
            } else
            {
                fprintf(stderr, "[image] 内存 SVG 光栅化失败：hint=%s len=%d rc=%d\n", hint ? hint : "", len, rc);
            }
        }
        if(!data)
        {
            // WebP / Other stb unrecognized formats handed over to the system WIC (welcome page headers are WebP bytes).
            // WebP/其它 stb 不认的格式交给系统 WIC（欢迎页头像就是 WebP 字节）。
            unsigned char *rgba = NULL;
            int ww = 0, hh = 0;
            if(mini_ele_wic_decode(bytes, len, &rgba, &ww, &hh) == 0 && rgba && ww > 0 && hh > 0)
            {
                data = rgba;
                w = ww;
                h = hh;
                comp = 4;
            }
        }
    }
    if(!data) return NULL;

    render_image_t *img = (render_image_t *) calloc(1, sizeof(*img));
    if(!img)
    {
        stbi_image_free(data);
        return NULL;
    }
    img->width = w;
    img->height = h;
    img->rgba = data;
    snprintf(img->path, sizeof(img->path), "%s", hint ? hint : "<memory>");
    return img;
}

void render_image_free(render_image_t *img)
{
    if(!img) return;
    if(img->rgba) stbi_image_free(img->rgba);
    free(img);
}

int render_image_width(render_image_t *img)
{
    return img ? img->width : 0;
}

int render_image_height(render_image_t *img)
{
    return img ? img->height : 0;
}

// Phase 64: Loan decoded RGBA8 pixels to WebGL texture upload.
// Returns an internal cache pointer with a life cycle consistent with render_image_t and no free caller.
// 阶段64：把已解码的 RGBA8 像素借给 WebGL 纹理上传。
// 返回内部缓存指针，生命周期跟 render_image_t 一致，调用方不得 free。
const unsigned char *render_image_rgba(render_image_t *img)
{
    return img ? img->rgba : NULL;
}

// Double Linear Sample + Crop
// 双线性采样 + 裁剪
void render_draw_image(render_ctx_t *ctx, render_image_t *img, int x, int y, int w, int h, float opacity)
{
    render_draw_image_rounded(ctx, img, x, y, w, h, opacity, x, y, w, h, NULL);
}

void render_draw_image_rounded(render_ctx_t *ctx, render_image_t *img, int x, int y, int w, int h, float opacity,
                               int bx, int by, int bw, int bh, const render_corner corners[4])
{
    if(!ctx || !img || img->width <= 0 || img->height <= 0 || w <= 0 || h <= 0) return;

    rr_geom g;
    int     use_mask = 0;
    if(corners)
    {
        for(int i = 0; i < 4; ++i)
            if(corners[i].rx > 0.0f || corners[i].ry > 0.0f) use_mask = 1;
        if(use_mask) rr_geom_build(&g, bx, by, bw, bh, corners);
    }

    recti clip = ctx_clip_bounds(ctx);
    recti want = {x, y, x + w, y + h};
    recti in   = rect_intersect(clip, want);
    if(in.x1 <= in.x0 || in.y1 <= in.y0) return;

    for(int py = in.y0; py < in.y1; ++py)
    {
        float v  = ((float) (py - y) + 0.5f) / (float) h;
        float sy = v * (float) img->height - 0.5f;
        if(sy < 0.0f) sy = 0.0f;
        if(sy > (float) (img->height - 1)) sy = (float) (img->height - 1);
        int   y0 = (int) sy;
        int   y1 = y0 + 1 < img->height ? y0 + 1 : y0;
        float fy = sy - (float) y0;

        for(int px = in.x0; px < in.x1; ++px)
        {
            float u  = ((float) (px - x) + 0.5f) / (float) w;
            float sx = u * (float) img->width - 0.5f;
            if(sx < 0.0f) sx = 0.0f;
            if(sx > (float) (img->width - 1)) sx = (float) (img->width - 1);
            int   x0 = (int) sx;
            int   x1 = x0 + 1 < img->width ? x0 + 1 : x0;
            float fx = sx - (float) x0;

            const unsigned char *p00 = img->rgba + ((size_t) y0 * img->width + x0) * 4;
            const unsigned char *p10 = img->rgba + ((size_t) y0 * img->width + x1) * 4;
            const unsigned char *p01 = img->rgba + ((size_t) y1 * img->width + x0) * 4;
            const unsigned char *p11 = img->rgba + ((size_t) y1 * img->width + x1) * 4;

            uint32_t c00 = MKE_RGBA(p00[0], p00[1], p00[2], p00[3]);
            uint32_t c10 = MKE_RGBA(p10[0], p10[1], p10[2], p10[3]);
            uint32_t c01 = MKE_RGBA(p01[0], p01[1], p01[2], p01[3]);
            uint32_t c11 = MKE_RGBA(p11[0], p11[1], p11[2], p11[3]);

            // Plugin value by channel
            // 按通道插值
            float out[4] = {0};
            for(int ch = 0; ch < 4; ++ch)
            {
                float shift = (float) (ch * 8);
                float v00   = (float) ((c00 >> (int) shift) & 0xFF);
                float v10   = (float) ((c10 >> (int) shift) & 0xFF);
                float v01   = (float) ((c01 >> (int) shift) & 0xFF);
                float v11   = (float) ((c11 >> (int) shift) & 0xFF);
                float top   = v00 + (v10 - v00) * fx;
                float bot   = v01 + (v11 - v01) * fx;
                out[ch]     = top + (bot - top) * fy;
            }
            uint32_t color = MKE_RGBA((uint32_t) (out[0] + 0.5f), (uint32_t) (out[1] + 0.5f),
                                      (uint32_t) (out[2] + 0.5f), (uint32_t) (out[3] * opacity + 0.5f));
            if(use_mask)
            {
                float cov = rr_coverage(&g, px, py);
                if(cov <= 0.0f) continue;
                color = (color & 0x00FFFFFFu) |
                        ((uint32_t) (((color >> 24) & 0xFF) * cov + 0.5f) << 24);
            }
            blend_px(ctx, px, py, color, 1.0f);
        }
    }
}

/* ------------------------------------------------------------------------- */
// Phase 14: Post a piece RGBA8 bitmap on the canvas (<canvas> content)
// 阶段14：把一块 RGBA8 位图贴到画布上（<canvas> 的内容）
/* ------------------------------------------------------------------------- */

// And render_draw_image the same two-linear sampling and calibration, the only difference being"where pixels come from":
// Over there is render_image_t (Cache of file decoded), this is canvas_ity handed over naked RGBA.
// Alpha walks the same mix of blend_px so canvas' translucent pixels can be folded correctly in the page background.
// 和 render_draw_image 同一套双线性采样与裁剪口径，区别只有"像素从哪来"：
// 那边是 render_image_t（文件解码后缓存），这边是 canvas_ity 交出的裸 RGBA。
// alpha 走 blend_px 的同一个混合，所以 canvas 的半透明像素能正确叠在页面背景上。
void render_blit_rgba(render_ctx_t *ctx, const unsigned char *rgba, int iw, int ih,
                      int x, int y, int w, int h, float opacity)
{
    if(!ctx || !rgba || iw <= 0 || ih <= 0 || w <= 0 || h <= 0) return;

    recti clip = ctx_clip_bounds(ctx);
    recti want = {x, y, x + w, y + h};
    recti in   = rect_intersect(clip, want);
    {
        static int _dbg = 0;
        if(getenv("WEBGLANCE_DEBUG_BLIT") && _dbg < 4)
        {
            ++_dbg;
            const unsigned char *m = rgba + ((size_t) (ih / 2) * iw + iw / 2) * 4;
            fprintf(stderr, "[blit-dbg] clip=%d,%d-%d,%d in=%d,%d-%d,%d src=%d,%d mid=%d,%d,%d,%d canvas=%ux%u\n",
                    clip.x0, clip.y0, clip.x1, clip.y1, in.x0, in.y0, in.x1, in.y1, iw, ih,
                    (int) m[0], (int) m[1], (int) m[2], (int) m[3],
                    (unsigned) ctx->canvas.width, (unsigned) ctx->canvas.height);
        }
    }
    if(in.x1 <= in.x0 || in.y1 <= in.y0) return;

    const int stride = iw * 4;

    // Integer multiplication (internally press PIXEL_BUDGET for rendering and re-advertise 720p is the most common form):
    // Double-linear pixels with 4 take-up points + 12 floats plus; 2x/3x duplicated in a block at almost the same visual value
    // (The source is inherently low-resolution rendering), the cost can be reduced to about one third.
    // 整数倍放大（内部按 PIXEL_BUDGET 渲染后再贴回 720p 是最常见的形态）：
    // 双线性每像素要 4 次取点 + 12 次浮点乘加；2x/3x 用块复制在视觉上几乎等价
    // （源本来就是低分辨率渲染），成本能降到三分之一左右。
    if(opacity >= 0.999f && in.x0 == x && in.y0 == y && in.x1 == x + w && in.y1 == y + h &&
       w % iw == 0 && h % ih == 0 && (w / iw) == (h / ih))
    {
        const int k = w / iw;
        if(k >= 2 && k <= 4)
        {
            for(int sy = 0; sy < ih; ++sy)
            {
                const unsigned char *src = rgba + (size_t) sy * stride;
                for(int ky = 0; ky < k; ++ky)
                {
                    int py = y + sy * k + ky;
                    for(int sx = 0; sx < iw; ++sx)
                    {
                        uint32_t color = MKE_RGBA(src[sx * 4 + 0], src[sx * 4 + 1],
                                                  src[sx * 4 + 2],
                                                  (uint32_t) (src[sx * 4 + 3] * opacity + 0.5f));
                        int px0 = x + sx * k;
                        for(int kx = 0; kx < k; ++kx) blend_px(ctx, px0 + kx, py, color, 1.0f);
                    }
                }
            }
            return;
        }
    }

    // Not several times the integer, but a common occurrence for the whole block (1276 x 690 window)
    // Replace the two-linear with the recent Neighbourhood List. Each pixel is taken from 4 + 12 float points multiplied to 1 take point.
    // 非整数倍但整块可见的常见情形（1276x690 的窗口里放 640x360 的 drawingBuffer）：
    // 用最近邻查表代替双线性。每像素从 4 次取点 + 12 次浮点乘加降到 1 次取点。
    static int blit_nearest = -1;
    if(blit_nearest < 0)
    {
        const char *env = getenv("WEBGLANCE_BLIT_NEAREST");
        blit_nearest = (env && env[0] == '1') ? 1 : 0;
    }
    if(blit_nearest && opacity >= 0.999f && in.x0 == x && in.y0 == y &&
       in.x1 == x + w && in.y1 == y + h)
    {
        static int *nxs = NULL;
        static int  nxcap = 0;
        if(w > nxcap)
        {
            nxs = (int *) realloc(nxs, (size_t) w * sizeof(int));
            nxcap = w;
        }
        for(int i = 0; i < w; ++i)
        {
            int sx = (int) ((((float) (x + i) + 0.5f) / (float) w) * (float) iw);
            if(sx < 0) sx = 0;
            if(sx > iw - 1) sx = iw - 1;
            nxs[i] = sx;
        }
        for(int py = y; py < y + h; ++py)
        {
            int sy = (int) ((((float) (py - y) + 0.5f) / (float) h) * (float) ih);
            if(sy < 0) sy = 0;
            if(sy > ih - 1) sy = ih - 1;
            const unsigned char *row = rgba + (size_t) sy * stride;
            for(int i = 0; i < w; ++i)
            {
                const unsigned char *s = row + (size_t) nxs[i] * 4;
                uint32_t color = MKE_RGBA(s[0], s[1], s[2], (uint32_t) (s[3] * opacity + 0.5f));
                blend_px(ctx, x + i, py, color, 1.0f);
            }
        }
        return;
    }

    // Horizontal sampling points (source column, subcolumn, mixed coefficient) are only related to x maps, not py:
    // Count it all over again. u sx clamp fx,
    // 400x300 amplified to 700x528 is 370,000 divisions and clamms, all duplicated.
    // 横向采样点（源列、次列、混合系数）只跟 x 映射有关，跟 py 无关：
    // 一次算好整行复用。原来的写法每像素都要算一遍 u → sx → clamp → fx，
    // 400×300 放大到 700×528 就是 37 万次除法和 clamp，全是重复劳动。
    int cw = in.x1 - in.x0;
    static int   *tc0 = NULL;
    static int   *tc1 = NULL;
    static int    tcap = 0;
    static float *tfx = NULL;
    if(cw > tcap)
    {
        tc0 = (int *) realloc(tc0, (size_t) cw * sizeof(int));
        tc1 = (int *) realloc(tc1, (size_t) cw * sizeof(int));
        tfx = (float *) realloc(tfx, (size_t) cw * sizeof(float));
        tcap = cw;
    }
    for(int i = 0; i < cw; ++i)
    {
        int   px = in.x0 + i;
        float u  = ((float) (px - x) + 0.5f) / (float) w;
        float sx = u * (float) iw - 0.5f;
        if(sx < 0.0f) sx = 0.0f;
        if(sx > (float) (iw - 1)) sx = (float) (iw - 1);
        int x0 = (int) sx;
        tc0[i]  = x0;
        tc1[i]  = x0 + 1 < iw ? x0 + 1 : x0;
        tfx[i]  = sx - (float) x0;
    }

    for(int py = in.y0; py < in.y1; ++py)
    {
        float v  = ((float) (py - y) + 0.5f) / (float) h;
        float sy = v * (float) ih - 0.5f;
        if(sy < 0.0f) sy = 0.0f;
        if(sy > (float) (ih - 1)) sy = (float) (ih - 1);
        int   y0 = (int) sy;
        int   y1 = y0 + 1 < ih ? y0 + 1 : y0;
        float fy = sy - (float) y0;

        for(int i = 0; i < cw; ++i)
        {
            int   px = in.x0 + i;
            int   x0 = tc0[i], x1 = tc1[i];
            float fx = tfx[i];

            const unsigned char *p00 = rgba + (size_t) y0 * stride + x0 * 4;
            const unsigned char *p10 = rgba + (size_t) y0 * stride + x1 * 4;
            const unsigned char *p01 = rgba + (size_t) y1 * stride + x0 * 4;
            const unsigned char *p11 = rgba + (size_t) y1 * stride + x1 * 4;

            float out[4];
            for(int ch = 0; ch < 4; ++ch)
            {
                float v00 = (float) p00[ch];
                float v10 = (float) p10[ch];
                float v01 = (float) p01[ch];
                float v11 = (float) p11[ch];
                float top = v00 + (v10 - v00) * fx;
                float bot = v01 + (v11 - v01) * fx;
                out[ch]   = top + (bot - top) * fy;
            }
            uint32_t color = MKE_RGBA((uint32_t) (out[0] + 0.5f), (uint32_t) (out[1] + 0.5f),
                                      (uint32_t) (out[2] + 0.5f), (uint32_t) (out[3] * opacity + 0.5f));
            blend_px(ctx, px, py, color, 1.0f);
        }
    }
}
/* ------------------------------------------------------------------------- */
// Export debug bitmap data
// 导出调试位图
/* ------------------------------------------------------------------------- */

int render_dump_png(const char *path, const uint32_t *pixels, int width, int height, int stride_px)
{
    if(!path || !pixels || width <= 0 || height <= 0) return 0;
    // Memory bytes are R, G, B, A (see headline description), which is exactly the order required by PNG
    // 内存里字节序是 R,G,B,A（见头文件说明），正好是 PNG 需要的顺序
    return stbi_write_png(path, width, height, 4, pixels, stride_px * 4);
}

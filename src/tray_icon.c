#include "tray_icon.h"

#include <string.h>

// Self-draw Tray Icon: Geometric Shape + 4x Supersamples, without any font/photo decodors.
// Shapes are described with a unified coordinates (0.1) and are not related to size:
// Bg dark round corner block (transparent bottom, fully transparent outside the round corner)
// Page White Page (Circumference)
// Headed Top Blue Header (cut by page, above following natural corner)
// Line 3 grey text lines
// The sample is"painted first, folded again": the more the top layer, the more the color is covered.
// 自绘托盘图标：几何形状 + 4× 超采样，不依赖任何字体/图片解码器。
// 形状用归一化坐标（0..1）描述，和尺寸无关：
// bg   深色圆角块（透明底，圆角外是全透明）
// page 白页面（圆角）
// head 页面顶部蓝色页眉（被 page 裁剪，所以上沿自然跟着圆角走）
// line 三条灰色文本线
// 取样时"先铺底、再叠上面"：越靠上的层后判，命中就覆盖颜色。

typedef struct
{
    float x0, y0, x1, y1, r;
} rrect;

static int rrect_has(const rrect *rc, float x, float y)
{
    if(x < rc->x0 || x > rc->x1 || y < rc->y0 || y > rc->y1) return 0;
    if(rc->r <= 0.0f) return 1;

    // Put the sample point in the indentation rectangular: it's in the square area above the corner, and then it's really round.
    // 把取样点夹进"内缩矩形"：夹得动说明在角上的方形区里，这时才真去算圆
    float cx = x < rc->x0 + rc->r ? rc->x0 + rc->r : (x > rc->x1 - rc->r ? rc->x1 - rc->r : x);
    float cy = y < rc->y0 + rc->r ? rc->y0 + rc->r : (y > rc->y1 - rc->r ? rc->y1 - rc->r : y);
    if(cx == x || cy == y) return 1;

    float dx = x - cx, dy = y - cy;
    return dx * dx + dy * dy <= rc->r * rc->r;
}

// Sampling at a normalized coordinates: rgb fills colour, returns 1 = there is something (untransparent), 0 = transparent
// 在归一化坐标取样：rgb 填颜色，返回 1 = 这点有东西（不透明），0 = 透明
static int icon_sample(float u, float v, unsigned char *rgb)
{
    static const rrect bg   = {0.055f, 0.055f, 0.945f, 0.945f, 0.235f};
    static const rrect page = {0.205f, 0.170f, 0.795f, 0.830f, 0.075f};

    if(!rrect_has(&bg, u, v)) return 0;

    // The tray background color #2E3742
    // 托盘背景色 #2E3742
    rgb[0] = 46;
    rgb[1] = 55;
    rgb[2] = 66;

    if(!rrect_has(&page, u, v)) return 1;

    if(v < 0.360f)
    {
        // #4 A90E2 : and the action label in the title bar Same
        // #4A90E2：和标题条那条活动标签亮线同色
        rgb[0] = 74;
        rgb[1] = 144;
        rgb[2] = 226;
        return 1;
    }

    // The tray foreground color #F2F4F7
    // 托盘前景色 #F2F4F7
    rgb[0] = 242;
    rgb[1] = 244;
    rgb[2] = 247;

    // Three text lines: first two full pages wide, last one short
    // 三条文本线：前两条齐页面宽，最后一条短一截
    {
        float lx0 = 0.270f, lx1 = (v > 0.660f && v < 0.720f) ? 0.590f : 0.730f;
        if(((v > 0.440f && v < 0.490f) || (v > 0.550f && v < 0.600f) || (v > 0.660f && v < 0.720f)) &&
           u > lx0 && u < lx1)
        {
            // The muted icon color #8A94A6
            // 弱化图标颜色 #8A94A6
            rgb[0] = 138;
            rgb[1] = 148;
            rgb[2] = 166;
        }
    }
    return 1;
}

int tray_icon_rgba(int size, unsigned char *out)
{
    if(!out || size < 8 || size > 256) return 0;

    // 4 x 4 sampling points per pixel: 1.4 billion pixels run only a few times in self-censorship at acceptable cost
    // 每像素 4×4 个取样点：14 亿像素也只在自检里跑几次，成本可以接受
    enum
    {
        SS = 4
    };

    for(int py = 0; py < size; ++py)
    {
        for(int px = 0; px < size; ++px)
        {
            float         rsum = 0, gsum = 0, bsum = 0;
            int           hit = 0;
            unsigned char rgb[3] = {0, 0, 0};

            for(int sy = 0; sy < SS; ++sy)
            {
                for(int sx = 0; sx < SS; ++sx)
                {
                    float u = ((float) px + ((float) sx + 0.5f) / SS) / (float) size;
                    float v = ((float) py + ((float) sy + 0.5f) / SS) / (float) size;
                    if(icon_sample(u, v, rgb))
                    {
                        // It's only an average"something"sample point, otherwise the edges will be darkened.
                        // 只平均"有东西"的取样点，否则边缘会被透明黑拖暗
                        rsum += rgb[0];
                        gsum += rgb[1];
                        bsum += rgb[2];
                        ++hit;
                    }
                }
            }

            unsigned char *d = out + ((size_t) py * (size_t) size + (size_t) px) * 4;
            if(hit == 0)
            {
                d[0] = d[1] = d[2] = d[3] = 0;
            } else
            {
                d[0] = (unsigned char) (rsum / (float) hit + 0.5f);
                d[1] = (unsigned char) (gsum / (float) hit + 0.5f);
                d[2] = (unsigned char) (bsum / (float) hit + 0.5f);
                d[3] = (unsigned char) (255.0f * (float) hit / (float) (SS * SS) + 0.5f);
            }
        }
    }
    return 1;
}

/* ------------------------------ ICO 容器 ------------------------------ */

static void put8(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char) (v & 0xFF);
}

static void put16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char) (v & 0xFF);
    p[1] = (unsigned char) ((v >> 8) & 0xFF);
}

static void put32(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char) (v & 0xFF);
    p[1] = (unsigned char) ((v >> 8) & 0xFF);
    p[2] = (unsigned char) ((v >> 16) & 0xFF);
    p[3] = (unsigned char) ((v >> 24) & 0xFF);
}

// Mirror size for individual dimensions: BITMAPINFOHEADER + XOR (BGRA) + AND (1bpp, line 4 bytes)
// 单个尺寸的镜像大小：BITMAPINFOHEADER + XOR(BGRA) + AND(1bpp, 行按 4 字节对齐)
static int ico_image_size(int size)
{
    int row_bytes = ((size + 31) / 32) * 4;
    return 40 + size * size * 4 + row_bytes * size;
}

// Write a 32bpp DIB : height write 2*size(XOR + AND stacked), pixels from bottom to bottom Let's go.
// 写一张 32bpp DIB：height 写 2*size（XOR + AND 叠在一起），像素自下而上
static int ico_write_image(int size, const unsigned char *rgba, unsigned char *out)
{
    int mask_row = ((size + 31) / 32) * 4;
    int xor_bytes = size * size * 4;
    int mask_bytes = mask_row * size;
    unsigned char *hdr = out;
    unsigned char *xor_map = out + 40;
    unsigned char *mask = xor_map + xor_bytes;

    memset(hdr, 0, 40);
    put32(hdr + 0, 40);           /* biSize */
    put32(hdr + 4, (unsigned) size);      /* biWidth */
    // biHeight covers color and mask, two images
    // biHeight 覆盖颜色与掩码两张图
    put32(hdr + 8, (unsigned) (2 * size));
    put16(hdr + 12, 1);           /* biPlanes */
    put16(hdr + 14, 32);          /* biBitCount */
    // Compression mode is BI_RGB
    // 压缩模式为 BI_RGB
    put32(hdr + 16, 0);
    put32(hdr + 20, (unsigned) (xor_bytes + mask_bytes));

    for(int y = 0; y < size; ++y)
    {
        // ICO of which DIB is from bottom up: source rgba from top down, so line y takes line size-1-y
        // ICO 里的 DIB 是自下而上：源 rgba 自顶向下，所以第 y 行取源的第 size-1-y 行
        const unsigned char *src = rgba + ((size_t) (size - 1 - y) * (size_t) size) * 4;
        unsigned char       *dst = xor_map + (size_t) y * (size_t) size * 4;
        for(int x = 0; x < size; ++x)
        {
            dst[x * 4 + 0] = src[x * 4 + 2]; /* B */
            dst[x * 4 + 1] = src[x * 4 + 1]; /* G */
            dst[x * 4 + 2] = src[x * 4 + 0]; /* R */
            dst[x * 4 + 3] = src[x * 4 + 3]; /* A */
        }
    }

    // AND Mask: 1 = full transparency. 32bpp icon walks alpha, this table is only for the old version shell.
    // AND 掩码：1 = 全透明。32bpp 图标走 alpha，这张表只是为了兼容老版本 shell。
    memset(mask, 0, (size_t) mask_bytes);
    for(int y = 0; y < size; ++y)
    {
        const unsigned char *src = rgba + ((size_t) (size - 1 - y) * (size_t) size) * 4;
        unsigned char       *row = mask + (size_t) y * (size_t) mask_row;
        for(int x = 0; x < size; ++x)
        {
            if(src[x * 4 + 3] == 0) row[x >> 3] |= (unsigned char) (0x80 >> (x & 7));
        }
    }
    return 40 + xor_bytes + mask_bytes;
}

static int ico_build(const int *sizes, int count, unsigned char *out, int cap)
{
    if(!sizes || !out || count < 1 || count > 16) return 0;

    int total = 6 + 16 * count;
    int offsets[16];
    for(int i = 0; i < count; ++i)
    {
        if(sizes[i] < 8 || sizes[i] > 64) return 0;
        offsets[i] = total;
        total += ico_image_size(sizes[i]);
        if(total > cap) return 0;
    }

    memset(out, 0, 6 + (size_t) 16 * (size_t) count);
    // Zero means icon, not cursor
    // 0 表示图标，不是光标
    put16(out + 0, 0);
    // Resource type field equals one
    // 资源类型字段为 1
    put16(out + 2, 1);
    put16(out + 4, (unsigned) count);

    for(int i = 0; i < count; ++i)
    {
        int  s   = sizes[i];
        unsigned char *e = out + 6 + 16 * i;
        // Color count is 256, write zero
        // 颜色数为 256，写 0
        put8(e + 0, (unsigned) (s == 256 ? 0 : s));
        put8(e + 1, (unsigned) (s == 256 ? 0 : s));
        // Palette count is zero for 32bpp
        // 32bpp 的调色板数为 0
        put8(e + 2, 0);
        // Reserved header fields are zero
        // 保留头字段为 0
        put8(e + 3, 0);
        // Number of color planes
        // 颜色平面数
        put16(e + 4, 1);
        // Color depth in bits
        // 颜色位深
        put16(e + 6, 32);
        put32(e + 8, (unsigned) ico_image_size(s));
        put32(e + 12, (unsigned) offsets[i]);
    }

    // On board: static large arrays will be placed in GCC.data, white weight 256 KB file volume
    // 放栈上：静态大数组会被 GCC 放进 .data，白占 256 KB 文件体积
    unsigned char rgba[64 * 64 * 4];
    for(int i = 0; i < count; ++i)
    {
        if(!tray_icon_rgba(sizes[i], rgba)) return 0;
        if(ico_write_image(sizes[i], rgba, out + offsets[i]) != ico_image_size(sizes[i])) return 0;
    }
    return total;
}

int tray_icon_ico(const int *sizes, int count, unsigned char *out, int cap)
{
    return ico_build(sizes, count, out, cap);
}

int tray_icon_default_ico_cap(void)
{
    // 16/24/32/48 Four 32bpp: ≈17.4 KB, left to 20 KB is enough
    // 16/24/32/48 四张 32bpp：≈17.4 KB，留到 20 KB 就够宽裕
    return 20 * 1024;
}

int tray_icon_default_ico(unsigned char *out, int cap)
{
    int sizes[4] = {16, 24, 32, 48};
    return ico_build(sizes, 4, out, cap);
}

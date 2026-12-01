// Swpaint.h - Software painter backend (independent module)
// This is the only triangle that deals with the following:
// - Frame command line.
// - Cross-draw Global In-Face Sorting
// -Selected 16-bit pixels z-buffer
// - Near plane Sutherland-Hodgman Crop
// - Flatten and choose hidden lines.
// With WebGL host decomposition: target pixel buffer, viewport, pixel package transfer through the caller
// `Target` Enter; this module does not contain any headers of external GL backend/ host programs.
// swpaint.h —— 软件画家后端（独立模块）
// 这里只处理“已经把顶点变换/裁剪空间坐标算好”的三角形：
// - 帧级命令队列
// - 跨 draw 全局远→近排序
// - 可选的 16 位逐像素 z-buffer
// - 近平面 Sutherland-Hodgman 裁剪
// - 平涂与可选隐藏线描边
// 与 WebGL 宿主解耦：目标像素缓冲、viewport、像素打包位移都由调用方通过
// `Target` 传入；本模块不包含外部 GL 后端 / 宿主程序的任何头文件。
#ifndef WEBGLANCE_SWPAINT_H
#define WEBGLANCE_SWPAINT_H

#include <cstddef>
#include <cstdint>
#include <vector>

namespace mini_ele
{
namespace swpaint
{

// Target canvas. pixels are 32-bit packaged pixels; rshift/gshift/bshift/ashift and host
// The RGBA_TO_PIXEL layout is consistent. Software painters do not assume a fixed RGBA byte order.
// 目标画布。pixels 是 32 位打包像素；rshift/gshift/bshift/ashift 与宿主
// 的 RGBA_TO_PIXEL 布局一致。软件画家 不假设固定的 RGBA 字节顺序。
struct Target
{
    int      width = 0;
    int      height = 0;
    uint32_t *pixels = nullptr;
    int      rshift = 24;
    int      gshift = 16;
    int      bshift = 8;
    int      ashift = 0;
    int      viewport[4] = {0, 0, 0, 0};
    bool     depth_test = false;
    bool     blend = false;
    unsigned blend_src = 1;
    unsigned blend_dst = 0;

    uint32_t pack(unsigned char r, unsigned char g, unsigned char b, unsigned char a) const
    {
        return ((uint32_t) a << ashift) | ((uint32_t) r << rshift) |
               ((uint32_t) g << gshift) | ((uint32_t) b << bshift);
    }
    void unpack(uint32_t p, unsigned char *r, unsigned char *g, unsigned char *b, unsigned char *a) const
    {
        *r = (unsigned char) ((p >> rshift) & 0xFFu);
        *g = (unsigned char) ((p >> gshift) & 0xFFu);
        *b = (unsigned char) ((p >> bshift) & 0xFFu);
        *a = (unsigned char) ((p >> ashift) & 0xFFu);
    }
};

// Software painters own frame buffer: pixels only belong to software painters, not to external GL backbuf.
// 软件画家 自有帧缓冲：像素只归 软件画家，不向外部 GL 后端取 backbuf。
struct Framebuffer
{
    int      width = 0;
    int      height = 0;
    std::vector<uint32_t> pixels;

    void resize(int w, int h);
    void clear(uint32_t value = 0u);
};

struct Triangle
{
    float x[3];
    float y[3];
    float zv[3];
    float z;
    float r[3], g[3], b[3], a[3];
};

struct Line
{
    float x0, y0, x1, y1;
    float r, g, b, a;
};

class Painter
{
public:
    void configure(bool outline, bool trace, bool zbuf_enabled);
    bool outline() const { return outline_; }
    bool trace() const { return trace_; }
    bool zbuf_enabled() const { return zbuf_enabled_; }

    bool empty() const;
    size_t triangle_count() const { return tris_.size(); }

    // Static layer caches are to be accessed together with depth maps and are therefore open for reference.
    // 静态层缓存要把深度图一起存取，故开放引用。
    std::vector<unsigned short>& zbuf_ref() { return zbuf_; }
    const std::vector<unsigned short>& zbuf_ref() const { return zbuf_; }

    // Clear before you drop the previous frame line; return values indicate that pixels are actually written,
    // The caller then decides whether the label is dirty.
    // clear 前先把上一帧队列落盘；返回值表示是否真的写入了像素，
    // 调用方据此决定是否标脏。
    bool flush(const Target& target);
    void clear(const Target& target, const float color[4]);
    void reset_depth(const Target& target);
    void release_depth();

    // Model is the three vertex of the model space (used in the darkness of the facial line) and clip is the full cropping coordinates.
    // model 是模型空间三顶点（用于面法线明暗），clip 是齐次裁剪坐标。
    void add_triangle(const Target& target, const float model[3][3],
                      const float clip[3][4], const float color[4],
                      const float (*vcolor)[4] = nullptr);

private:
    void put(const Target& target, int x, int y, float r, float g, float b, float a) const;
    void line_px(const Target& target, const Line& l) const;
    void fill_triangle(const Target& target, const Triangle& t);

    bool outline_ = false;
    bool trace_ = false;
    bool zbuf_enabled_ = true;
    int flush_count_ = 0;
    std::vector<Triangle> tris_;
    std::vector<Line> lines_;
    std::vector<unsigned short> zbuf_;
};

} /* namespace swpaint */
} /* namespace mini_ele */

#endif

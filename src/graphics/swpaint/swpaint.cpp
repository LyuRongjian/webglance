#include "swpaint/swpaint.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace mini_ele
{
namespace swpaint
{

void Framebuffer::resize(int w, int h)
{
    width = w;
    height = h;
    pixels.assign((size_t) w * (size_t) h, 0u);
}

void Framebuffer::clear(uint32_t value)
{
    std::fill(pixels.begin(), pixels.end(), value);
}

void Painter::configure(bool outline, bool trace, bool zbuf_enabled)
{
    outline_ = outline;
    trace_ = trace;
    zbuf_enabled_ = zbuf_enabled;
}

bool Painter::empty() const
{
    return tris_.empty() && lines_.empty();
}

static float target_blend_factor(unsigned f, float src_a, float dst_a)
{
    switch(f)
    {
        case 0x0000u: return 0.0f;                    /* GL_ZERO */
        case 0x0001u: return 1.0f;                    /* GL_ONE */
        case 0x0302u: return src_a;                   /* GL_SRC_ALPHA */
        case 0x0303u: return 1.0f - src_a;            /* GL_ONE_MINUS_SRC_ALPHA */
        case 0x0304u: return dst_a;                   /* GL_DST_ALPHA */
        case 0x0305u: return 1.0f - dst_a;            /* GL_ONE_MINUS_DST_ALPHA */
        default: return 1.0f;
    }
}

void Painter::put(const Target& target, int x, int y, float r, float g, float b, float a) const
{
    if(!target.pixels || x < 0 || y < 0 || x >= target.width || y >= target.height) return;
    float cr = std::min(1.0f, std::max(0.0f, r));
    float cg = std::min(1.0f, std::max(0.0f, g));
    float cb = std::min(1.0f, std::max(0.0f, b));
    float ca = std::min(1.0f, std::max(0.0f, a));
    unsigned char rr = (unsigned char) (cr * 255.0f + 0.5f);
    unsigned char gg = (unsigned char) (cg * 255.0f + 0.5f);
    unsigned char bb = (unsigned char) (cb * 255.0f + 0.5f);
    unsigned char aa = (unsigned char) (ca * 255.0f + 0.5f);
    size_t idx = (size_t) y * (size_t) target.width + (size_t) x;
    uint32_t old = target.pixels[idx];
    if(!target.blend)
    {
        if(aa >= 255)
        {
            target.pixels[idx] = target.pack(rr, gg, bb, aa);
            return;
        }
        unsigned char orr, ogg, obb, oaa;
        target.unpack(old, &orr, &ogg, &obb, &oaa);
        float alpha = ca;
        unsigned char nr = (unsigned char) (rr * alpha + orr * (1.0f - alpha));
        unsigned char ng = (unsigned char) (gg * alpha + ogg * (1.0f - alpha));
        unsigned char nb = (unsigned char) (bb * alpha + obb * (1.0f - alpha));
        unsigned char na = (unsigned char) (aa + oaa * (1.0f - alpha));
        target.pixels[idx] = target.pack(nr, ng, nb, na);
        return;
    }
    unsigned char orr, ogg, obb, oaa;
    target.unpack(old, &orr, &ogg, &obb, &oaa);
    float sf = target_blend_factor(target.blend_src, ca, oaa / 255.0f);
    float df = target_blend_factor(target.blend_dst, ca, oaa / 255.0f);
    unsigned char nr = (unsigned char) std::min(255.0f, std::max(0.0f, (float) rr * sf + (float) orr * df));
    unsigned char ng = (unsigned char) std::min(255.0f, std::max(0.0f, (float) gg * sf + (float) ogg * df));
    unsigned char nb = (unsigned char) std::min(255.0f, std::max(0.0f, (float) bb * sf + (float) obb * df));
    unsigned char na = (unsigned char) std::min(255.0f, std::max(0.0f, (float) aa * sf + (float) oaa * df));
    target.pixels[idx] = target.pack(nr, ng, nb, na);
}

void Painter::clear(const Target& target, const float color[4])
{
    if(!target.pixels || target.width <= 0 || target.height <= 0) return;
    unsigned char r = (unsigned char) (std::min(1.0f, std::max(0.0f, color[0])) * 255.0f + 0.5f);
    unsigned char g = (unsigned char) (std::min(1.0f, std::max(0.0f, color[1])) * 255.0f + 0.5f);
    unsigned char b = (unsigned char) (std::min(1.0f, std::max(0.0f, color[2])) * 255.0f + 0.5f);
    unsigned char a = (unsigned char) (std::min(1.0f, std::max(0.0f, color[3])) * 255.0f + 0.5f);
    uint32_t p = target.pack(r, g, b, a);
    size_t n = (size_t) target.width * (size_t) target.height;
    for(size_t i = 0; i < n; ++i) target.pixels[i] = p;
}

void Painter::reset_depth(const Target& target)
{
    if(!zbuf_enabled_)
    {
        zbuf_.clear();
        return;
    }
    size_t n = (size_t) target.width * (size_t) target.height;
    if(n == 0) return;
    if(zbuf_.size() != n) zbuf_.assign(n, 0xFFFFu);
    else std::fill(zbuf_.begin(), zbuf_.end(), 0xFFFFu);
}

void Painter::release_depth()
{
    zbuf_.clear();
}

static inline unsigned short depth_u16(float z)
{
    float n = z * 0.5f + 0.5f;
    n = std::min(1.0f, std::max(0.0f, n));
    return (unsigned short) (n * 65535.0f + 0.5f);
}

void Painter::line_px(const Target& target, const Line& l) const
{
    float dx = l.x1 - l.x0;
    float dy = l.y1 - l.y0;
    int steps = (int) std::max(std::fabs(dx), std::fabs(dy));
    if(steps <= 0)
    {
        put(target, (int) std::lround(l.x0), (int) std::lround(l.y0), l.r, l.g, l.b, l.a);
        return;
    }
    for(int i = 0; i <= steps; ++i)
    {
        float t = (float) i / (float) steps;
        int x = (int) std::lround(l.x0 + dx * t);
        int y = (int) std::lround(l.y0 + dy * t);
        // The line is drawn first, then the surface is filled: the line will only be exposed outside the contours and the internal diagonal line will be covered flatly.
        // 先画线、后填面：线只会在轮廓外露，内部对角线会被平涂盖住。
        put(target, x, y, l.r, l.g, l.b, l.a);
        put(target, x + 1, y, l.r, l.g, l.b, l.a);
        put(target, x, y + 1, l.r, l.g, l.b, l.a);
        put(target, x - 1, y, l.r, l.g, l.b, l.a);
        put(target, x, y - 1, l.r, l.g, l.b, l.a);
    }
}

void Painter::fill_triangle(const Target& target, const Triangle& t)
{
    int minx = (int) std::floor(std::min(t.x[0], std::min(t.x[1], t.x[2])));
    int maxx = (int) std::ceil(std::max(t.x[0], std::max(t.x[1], t.x[2])));
    int miny = (int) std::floor(std::min(t.y[0], std::min(t.y[1], t.y[2])));
    int maxy = (int) std::ceil(std::max(t.y[0], std::max(t.y[1], t.y[2])));
    minx = std::max(0, minx); miny = std::max(0, miny);
    maxx = std::min(target.width - 1, maxx); maxy = std::min(target.height - 1, maxy);
    if(minx > maxx || miny > maxy) return;

    float d = (t.y[1] - t.y[2]) * (t.x[0] - t.x[2]) + (t.x[2] - t.x[1]) * (t.y[0] - t.y[2]);
    if(std::fabs(d) < 1e-6f) return;
    bool depth = zbuf_enabled_ && target.depth_test;
    if(depth && zbuf_.size() != (size_t) target.width * (size_t) target.height)
        zbuf_.assign((size_t) target.width * (size_t) target.height, 0xFFFFu);
    for(int y = miny; y <= maxy; ++y)
        for(int x = minx; x <= maxx; ++x)
        {
            float px = (float) x + 0.5f;
            float py = (float) y + 0.5f;
            float w0 = ((t.y[1] - t.y[2]) * (px - t.x[2]) + (t.x[2] - t.x[1]) * (py - t.y[2])) / d;
            float w1 = ((t.y[2] - t.y[0]) * (px - t.x[2]) + (t.x[0] - t.x[2]) * (py - t.y[2])) / d;
            float w2 = 1.0f - w0 - w1;
            if(w0 < -0.001f || w1 < -0.001f || w2 < -0.001f) continue;

            if(depth)
            {
                size_t at = (size_t) y * (size_t) target.width + (size_t) x;
                unsigned short dz = depth_u16(t.zv[0] * w0 + t.zv[1] * w1 + t.zv[2] * w2);
                if(dz > zbuf_[at]) continue;
                zbuf_[at] = dz;
            }
            float cr = t.r[0] * w0 + t.r[1] * w1 + t.r[2] * w2;
            float cg = t.g[0] * w0 + t.g[1] * w1 + t.g[2] * w2;
            float cb = t.b[0] * w0 + t.b[1] * w1 + t.b[2] * w2;
            float ca = t.a[0] * w0 + t.a[1] * w1 + t.a[2] * w2;
            put(target, x, y, cr, cg, cb, ca);
        }
}

bool Painter::flush(const Target& target)
{
    if(empty()) return false;
    size_t ntris = tris_.size();
    size_t nlines = lines_.size();
    for(const Line& l : lines_) line_px(target, l);
    std::sort(tris_.begin(), tris_.end(),
              [](const Triangle& a, const Triangle& b) { return a.z > b.z; });
    for(const Triangle& t : tris_) fill_triangle(target, t);

    tris_.clear();
    lines_.clear();
    if(trace_ && flush_count_ < 5)
        std::fprintf(stderr, "[swpaint] flush #%d tris=%zu lines=%zu\n",
                     ++flush_count_, ntris, nlines);
    return true;
}

void Painter::add_triangle(const Target& target, const float model[3][3],
                           const float clip[3][4], const float color[4],
                           const float (*vcolor)[4])
{
    int vx = target.viewport[0], vy = target.viewport[1];
    int vw = target.viewport[2], vh = target.viewport[3];
    if(vw <= 0) { vw = target.width; vx = 0; }
    if(vh <= 0) { vh = target.height; vy = 0; }

    struct zvert { float x, y, z; float c[4]; };
    auto project = [&](const float c[4], zvert& v) -> bool
    {
        if(c[3] < 1e-5f) return false;
        float nx = c[0] / c[3];
        float ny = c[1] / c[3];
        float nz = c[2] / c[3];
        v.x = (float) vx + (nx * 0.5f + 0.5f) * (float) vw;
        v.y = (float) target.height - ((float) vy + (ny * 0.5f + 0.5f) * (float) vh);
        v.z = nz;
        return true;
    };

    // Near-level cut: the whole triangle is thrown away with a single vertex.
    // When the lens closes to/vails the object, the pond, the tree crown will disappear. It's in full space.
    // W=eps do Sutherland-Hodgman, then take the polygon fan back to the triangle.
    // 近平面裁剪：原实现只要有一个顶点 w<=0 就丢掉整个三角形，
    // 镜头贴近/掠过物体时会让水塘、树冠整块消失。这里在齐次空间
    // 对 w=eps 做 Sutherland-Hodgman，再把多边形扇形拆回三角形。
    const float eps = 1e-5f;
    bool inside[3];
    for(int i = 0; i < 3; ++i) inside[i] = clip[i][3] > eps;
    zvert poly[4];
    int pn = 0;
    for(int i = 0; i < 3; ++i)
    {
        int j = (i + 1) % 3;
        if(inside[i])
        {
            zvert v;
            if(project(clip[i], v))
            {
                for(int k = 0; k < 4; ++k) v.c[k] = vcolor ? vcolor[i][k] : color[k];
                if(pn < 4) poly[pn++] = v;
            }
        }
        if(inside[i] != inside[j])
        {
            float t = (eps - clip[i][3]) / (clip[j][3] - clip[i][3]);
            float h[4];
            for(int k = 0; k < 4; ++k) h[k] = clip[i][k] + (clip[j][k] - clip[i][k]) * t;
            zvert v;
            if(project(h, v))
            {
                for(int k = 0; k < 4; ++k)
                {
                    float ci = vcolor ? vcolor[i][k] : color[k];
                    float cj = vcolor ? vcolor[j][k] : color[k];
                    v.c[k] = ci + (cj - ci) * t;
                }
                if(pn < 4) poly[pn++] = v;
            }
        }
    }
    if(pn < 3) return;

    float n[3] = {
        (model[1][1] - model[0][1]) * (model[2][2] - model[0][2]) - (model[1][2] - model[0][2]) * (model[2][1] - model[0][1]),
        (model[1][2] - model[0][2]) * (model[2][0] - model[0][0]) - (model[1][0] - model[0][0]) * (model[2][2] - model[0][2]),
        (model[1][0] - model[0][0]) * (model[2][1] - model[0][1]) - (model[1][1] - model[0][1]) * (model[2][0] - model[0][0])
    };
    float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    float shade = 1.0f;
    if(len > 1e-6f)
    {
        n[0] /= len; n[1] /= len; n[2] /= len;
        float d = std::fabs(n[0] * 0.35f + n[1] * 0.55f + n[2] * 0.75f);
        shade = 0.48f + 0.52f * d;
    }

    for(int i = 1; i + 1 < pn; ++i)
    {
        Triangle t;
        const zvert* a = &poly[0];
        const zvert* b = &poly[i];
        const zvert* c = &poly[i + 1];
        t.x[0] = a->x; t.y[0] = a->y; t.zv[0] = a->z;
        t.x[1] = b->x; t.y[1] = b->y; t.zv[1] = b->z;
        t.x[2] = c->x; t.y[2] = c->y; t.zv[2] = c->z;
        t.z = (a->z + b->z + c->z) / 3.0f;
        const zvert* vv[3] = {a, b, c};
        for(int k = 0; k < 3; ++k)
        {
            t.r[k] = std::min(1.0f, std::max(0.0f, vv[k]->c[0] * shade));
            t.g[k] = std::min(1.0f, std::max(0.0f, vv[k]->c[1] * shade));
            t.b[k] = std::min(1.0f, std::max(0.0f, vv[k]->c[2] * shade));
            t.a[k] = std::min(1.0f, std::max(0.0f, vv[k]->c[3]));
        }
        tris_.push_back(t);
    }

    const float line_color[4] = {0.96f, 0.84f, 0.62f, 1.0f};
    if(outline_)
    {
        for(int i = 0; i < pn; ++i)
        {
            int j = (i + 1) % pn;
            Line l = {poly[i].x, poly[i].y, poly[j].x, poly[j].y,
                      line_color[0], line_color[1], line_color[2], line_color[3]};
            lines_.push_back(l);
        }
    }
}

} /* namespace swpaint */
} /* namespace mini_ele */

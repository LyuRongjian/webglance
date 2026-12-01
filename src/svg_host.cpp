#include "svg_host.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// Nanosvg is a single-head file library licensed by zlib and is introduced in bytes (R1) under deps/naosvg.
// The realization of macros can only be defined once in a compiler, so they are collected here.
// nanosvg 是 zlib 许可的单头文件库，放在 deps/nanosvg 下逐字节原样引入（R1）。
// 实现宏只能在一个编译单元里定义一次，所以统一收在这里。
#define NANOSVG_IMPLEMENTATION
#include "nanosvg.h"
#define NANOSVGRAST_IMPLEMENTATION
#include "nanosvgrast.h"

namespace mini_ele
{
bool svg_rasterize(const std::string& svg, int out_w, int out_h, std::vector<unsigned char>& rgba)
{
    rgba.clear();
    if(svg.empty() || out_w <= 0 || out_h <= 0 || out_w > 512 || out_h > 512) return false;

    NSVGimage* image = nsvgParse(const_cast<char*>(svg.c_str()), "px", 96.0f);
    if(!image) return false;
    if(image->width <= 0.0f || image->height <= 0.0f)
    {
        nsvgDelete(image);
        return false;
    }

    float scale = std::min((float) out_w / image->width, (float) out_h / image->height);
    if(scale <= 0.0f || !std::isfinite(scale))
    {
        nsvgDelete(image);
        return false;
    }

    NSVGrasterizer* rast = nsvgCreateRasterizer();
    if(!rast)
    {
        nsvgDelete(image);
        return false;
    }

    const int stride = out_w * 4;
    rgba.assign((size_t) out_w * out_h * 4, 0);

    float draw_w = image->width * scale;
    float draw_h = image->height * scale;
    float tx     = ((float) out_w - draw_w) * 0.5f;
    float ty     = ((float) out_h - draw_h) * 0.5f;

    nsvgRasterize(rast, image, tx, ty, scale, rgba.data(), out_w, out_h, stride);

    nsvgDeleteRasterizer(rast);
    nsvgDelete(image);
    return true;
}
}

// C side image loader portal (render_olive.c : transform the.svg raster on disk into RGBA8.
// Natural dimensions are taken by VewBox and shrink to within 512; returns 0 succeeded, rgba released by free().
// C 侧图片加载器的入口（render_olive.c 用）：把磁盘上的 .svg 光栅化成 RGBA8。
// 自然尺寸按 viewBox 取，超过 512 等比缩到 512 内；返回 0 成功，rgba 由 free() 释放。
extern "C" int mini_ele_svg_rasterize_file(const char* path, int max_w, int max_h,
                                           unsigned char** out_rgba, int* out_w, int* out_h)
{
    if(!path || !path[0] || !out_rgba || !out_w || !out_h) return -1;
    if(max_w <= 0 || max_w > 512) max_w = 512;
    if(max_h <= 0 || max_h > 512) max_h = 512;

    NSVGimage* image = nsvgParseFromFile(path, "px", 96.0f);
    if(!image) return -2;
    if(image->width <= 0.0f || image->height <= 0.0f)
    {
        nsvgDelete(image);
        return -3;
    }

    float scale = std::min(1.0f, std::min((float) max_w / image->width, (float) max_h / image->height));
    int   w = (int) std::lround(image->width * scale);
    int   h = (int) std::lround(image->height * scale);
    nsvgDelete(image);
    if(w <= 0 || h <= 0) return -4;

    std::vector<unsigned char> rgba;
    {
        // Svg_rasterize Strings only; here the object size is again analysed.
        // svg_rasterize 只收字符串；这里重新按目标尺寸解析一次。
        NSVGimage* img = nsvgParseFromFile(path, "px", 96.0f);
        if(!img) return -5;
        if(w > img->width || h > img->height)
        {
            w = (int) std::lround(img->width);
            h = (int) std::lround(img->height);
        }
        NSVGrasterizer* rast = nsvgCreateRasterizer();
        if(!rast)
        {
            nsvgDelete(img);
            return -6;
        }
        rgba.assign((size_t) w * h * 4, 0);
        float draw_scale = std::min((float) w / img->width, (float) h / img->height);
        float tx = ((float) w - img->width * draw_scale) * 0.5f;
        float ty = ((float) h - img->height * draw_scale) * 0.5f;
        nsvgRasterize(rast, img, tx, ty, draw_scale, rgba.data(), w, h, w * 4);
        nsvgDeleteRasterizer(rast);
        nsvgDelete(img);
    }

    unsigned char* bytes = (unsigned char*) std::malloc(rgba.size());
    if(!bytes) return -7;
    std::memcpy(bytes, rgba.data(), rgba.size());
    *out_rgba = bytes;
    *out_w = w;
    *out_h = h;
    return 0;
}

// Data URI / memory SVG. max_w / max_h For limited bands only, call to 512.
// data URI / 内存里的 SVG。max_w/max_h 只用于限幅，调用方给 512。
extern "C" int mini_ele_svg_rasterize_memory(const char* data, int len, int max_w, int max_h,
                                             unsigned char** out_rgba, int* out_w, int* out_h)
{
    if(!data || len <= 0 || !out_rgba || !out_w || !out_h) return -1;
    if(max_w <= 0 || max_w > 512) max_w = 512;
    if(max_h <= 0 || max_h > 512) max_h = 512;

    std::string svg(data, (size_t) len);
    NSVGimage* image = nsvgParse(&svg[0], "px", 96.0f);
    if(!image) return -2;
    if(image->width <= 0.0f || image->height <= 0.0f)
    {
        nsvgDelete(image);
        return -3;
    }

    float scale = std::min(1.0f, std::min((float) max_w / image->width, (float) max_h / image->height));
    int   w = (int) std::lround(image->width * scale);
    int   h = (int) std::lround(image->height * scale);
    if(w <= 0 || h <= 0)
    {
        nsvgDelete(image);
        return -4;
    }

    NSVGrasterizer* rast = nsvgCreateRasterizer();
    if(!rast)
    {
        nsvgDelete(image);
        return -5;
    }
    std::vector<unsigned char> rgba((size_t) w * h * 4, 0);
    float draw_scale = std::min((float) w / image->width, (float) h / image->height);
    float tx = ((float) w - image->width * draw_scale) * 0.5f;
    float ty = ((float) h - image->height * draw_scale) * 0.5f;
    nsvgRasterize(rast, image, tx, ty, draw_scale, rgba.data(), w, h, w * 4);
    nsvgDeleteRasterizer(rast);
    nsvgDelete(image);

    unsigned char* bytes = (unsigned char*) std::malloc(rgba.size());
    if(!bytes) return -6;
    std::memcpy(bytes, rgba.data(), rgba.size());
    *out_rgba = bytes;
    *out_w = w;
    *out_h = h;
    return 0;
}

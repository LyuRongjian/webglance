// Canvas_host.cpp —— Stage 14: <canvas>Bitmap + Font + Registry (only include canvas_ity of TU)
// No semantics are defined here for JS: how to parse the color string, the semantics of ctx.save/restore, and the shape of get ImageData.
// It's all on js_dom.cpp. This level only answers three things:
// 1. Does this node have a canvas? If not, create a w×h canvas;
// 2. What does the canvas look like now (RGBA8)? The rendering team will come to collect it.
// 3. Which font is used for the text (canvas_ity only takes single TTF bytes).
// canvas_host.cpp —— 阶段14：<canvas> 位图 + 字体 + 注册表（唯一 include canvas_ity 的 TU）
// 这里不做任何 JS 语义：颜色字符串怎么解析、ctx.save/restore 的语义、getImageData 的形状，
// 全在 js_dom.cpp。这一层只回答三件事：
// 1. 这个节点有没有画布？没有就建一块 w×h 的；
// 2. 画布现在长什么样（RGBA8），渲染侧要来拿；
// 3. 文字用哪个字体（canvas_ity 只吃单个 TTF 的字节）。
#include "canvas_host.h"
#include "webgl_host.h"

// Canvas_ity is a"single-header + macro-enabled implementation"library: Declarations can be included anywhere, but **the implementation must be in only one place**.
// Enable this macro, otherwise there will either be duplicate definitions or the symbol will not be found in the entire project. This is the only place.
// Js_dom.cpp also includes the same header (only to get the declaration of the canvas class), but **does not** enable this macro.
// canvas_ity 是"单头文件 + 宏开启实现"的库：声明随处 include，**实现必须只有一处**
// 打开这个宏，否则要么重复定义、要么全工程都找不到符号。这里就是那唯一一处。
// js_dom.cpp 也 include 了同一个头（只为拿到 canvas 类的声明），但**没有**开这个宏。
#define CANVAS_ITY_IMPLEMENTATION 1
#include "canvas_ity.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace mini_ele
{

namespace
{

std::vector<canvas_entry *>                  g_entries;
std::unordered_map<lxb_dom_node_t *, canvas_entry *> g_by_node;

// Font raw bytes (one global copy)
// 字体原始字节（全局一份）
std::vector<unsigned char> g_font;
bool                       g_font_tried = false;
char                       g_font_path[512] = {0};

bool read_file_bytes(const char *path, std::vector<unsigned char> &out)
{
    FILE *f = std::fopen(path, "rb");
    if(!f) return false;
    long n = std::ftell(f);
    std::fseek(f, 0, SEEK_END);
    n = std::ftell(f);
    if(n <= 0)
    {
        std::fclose(f);
        return false;
    }
    std::fseek(f, 0, SEEK_SET);
    out.resize((size_t) n);
    size_t got = std::fread(out.data(), 1, (size_t) n, f);
    std::fclose(f);
    if(got != (size_t) n)
    {
        out.clear();
        return false;
    }
    return true;
}

// Canvas_ity 's set_font only recognizes"TrueType with glyf table": msyh.ttc sets like this, CFF outlines of OTF
// Parsing will fail. So, try each one in the candidate list, and keep the first set_font that returns true.
// canvas_ity 的 set_font 只认"带 glyf 表的 TrueType"：msyh.ttc 这类集合、CFF 轮廓的 OTF
// 会解析失败。所以按候选列表逐个试，第一个 set_font 返回 true 的留下。
bool load_font()
{
    if(g_font_tried) return !g_font.empty();
    g_font_tried = true;

    // The order prioritizes"Chinese readability": On the page, there are many more instances of fillText writing Chinese than just English.
    // Chinese fonts like Deng/simhei also include the full Latin alphabet. Fonts like seg/ui can only render square blocks.
    // Place it at the end only as a fallback (some lightweight versions of Windows do not have Simsun/SimHei).
    // 顺序按"中文可读"优先：页面上 fillText 写中文的场景比纯英文多得多，
    // 而 Deng/simhei 这类中文字体同时带完整的拉丁字母。seg/ui 之流只能画豆腐块，
    // 放在最后只当兜底（某些精简版 Windows 上没有等线/黑体）。
    static const char *kCandidates[] = {
        // Kai Ti: Chinese + Latin, the typeface most closely resembles the Microsoft YaHei used on the page
        // 等线：中文 + 拉丁，字形最接近页面用的雅黑
        "C:\\Windows\\Fonts\\Deng.ttf",
        // Font weight is bold
        // 字体粗细为黑体
        "C:\\Windows\\Fonts\\simhei.ttf",
        // Songti (collection, canvas_ity may not recognize)
        // 宋体（集合，canvas_ity 可能不认）
        "C:\\Windows\\Fonts\\simsun.ttc",
        // Microsoft YaHei (set, canvas_ity may not recognize)
        // 微软雅黑（集合，canvas_ity 可能不认）
        "C:\\Windows\\Fonts\\msyh.ttc",
        // Segoe UI: Pure Latin fallback
        // Segoe UI：纯拉丁兜底
        "C:\\Windows\\Fonts\\segoeui.ttf",
        "C:\\Windows\\Fonts\\arial.ttf",
    };

    for(const char *path : kCandidates)
    {
        std::vector<unsigned char> data;
        if(!read_file_bytes(path, data)) continue;

        canvas_ity::canvas probe(4, 4);
        if(!probe.set_font(data.data(), (int) data.size(), 12.0f)) continue;

        g_font = std::move(data);
        std::snprintf(g_font_path, sizeof(g_font_path), "%s", path);
        std::fprintf(stderr, "[canvas] 字体 = %s（%zu 字节）\n", path, g_font.size());
        return true;
    }

    std::fprintf(stderr, "[canvas] 找不到可用的 TrueType 字体，fillText / measureText 将不生效\n");
    return false;
}

} /* namespace */

canvas_entry *canvas_create(lxb_dom_node_t *node, lxb_html_document_t *doc, int width, int height)
{
    if(!node) return nullptr;

    auto it = g_by_node.find(node);
    if(it != g_by_node.end()) return it->second;

    if(width < 1) width = 1;
    if(height < 1) height = 1;
    if(width > 32768 || height > 32768)
    {
        std::fprintf(stderr, "[canvas] 尺寸 %dx%d 超出 canvas_ity 的上限（1..32768）\n", width, height);
        return nullptr;
    }

    canvas_entry *e = new canvas_entry();
    e->node = node;
    e->doc  = doc;
    e->w    = width;
    e->h    = height;
    e->cv   = new canvas_ity::canvas(width, height);
    if(!e->cv)
    {
        delete e;
        return nullptr;
    }

    g_entries.push_back(e);
    g_by_node.emplace(node, e);
    return e;
}

canvas_entry *canvas_for(lxb_dom_node_t *node)
{
    if(!node) return nullptr;
    auto it = g_by_node.find(node);
    return it == g_by_node.end() ? nullptr : it->second;
}

void canvas_destroy(canvas_entry *e)
{
    if(!e) return;
    g_by_node.erase(e->node);
    for(size_t i = 0; i < g_entries.size(); ++i)
    {
        if(g_entries[i] == e)
        {
            g_entries.erase(g_entries.begin() + (std::ptrdiff_t) i);
            break;
        }
    }
    delete e->cv;
    if(e->gl) webgl_destroy(e->gl);
    std::free(e->rgba);
    delete e;
}

void canvas_attach_webgl(canvas_entry *e, webgl_ctx *gl)
{
    if(!e) return;
    if(e->gl) webgl_destroy(e->gl);
    e->gl = gl;
}

int canvas_resize(canvas_entry *e, int width, int height)
{
    if(!e) return 0;
    if(width < 1) width = 1;
    if(height < 1) height = 1;
    if(width > 32768 || height > 32768)
    {
        std::fprintf(stderr, "[canvas] 尺寸 %dx%d 超出上限（1..32768）\n", width, height);
        return 0;
    }
    if(e->w == width && e->h == height) return 1;

    if(e->gl)
    {
        if(!webgl_resize(e->gl, width, height)) return 0;
    }
    else
    {
        canvas_ity::canvas *cv = new canvas_ity::canvas(width, height);
        if(!cv) return 0;
        delete e->cv;
        e->cv = cv;
    }

    e->w = width;
    e->h = height;
    e->read_version = -1;
    ++e->version;
    return 1;
}

void canvas_forget_document(lxb_html_document_t *doc)
{
    if(!doc) return;
    std::vector<canvas_entry *> kill;
    for(canvas_entry *e : g_entries)
    {
        if(e->doc == doc) kill.push_back(e);
    }
    for(canvas_entry *e : kill) canvas_destroy(e);
}

int  canvas_width(const canvas_entry *e) { return e ? e->w : 0; }
int  canvas_height(const canvas_entry *e) { return e ? e->h : 0; }
void canvas_touch(canvas_entry *e)
{
    if(e) ++e->version;
}

const unsigned char *canvas_pixels(canvas_entry *e, int *width, int *height)
{
    if(!e) return nullptr;
    if(e->gl) return webgl_pixels(e->gl, width, height);
    if(!e->cv) return nullptr;

    size_t need = (size_t) e->w * (size_t) e->h * 4;
    if(!e->rgba || e->rgba_cap < need)
    {
        std::free(e->rgba);
        e->rgba = (unsigned char *) std::malloc(need);
        if(!e->rgba)
        {
            e->rgba_cap = 0;
            return nullptr;
        }
        e->rgba_cap     = need;
        e->read_version = -1;
    }
    if(e->read_version != e->version)
    {
        e->cv->get_image_data(e->rgba, e->w, e->h, e->w * 4, 0, 0);
        e->read_version = e->version;
    }
    if(width) *width = e->w;
    if(height) *height = e->h;
    return e->rgba;
}

size_t canvas_count()
{
    return g_entries.size();
}

canvas_entry *canvas_at(size_t i, lxb_dom_node_t **node)
{
    if(i >= g_entries.size()) return nullptr;
    canvas_entry *e = g_entries[i];
    if(node) *node = e->node;
    return e;
}

const unsigned char *canvas_font_data(int *bytes)
{
    if(!load_font())
    {
        if(bytes) *bytes = 0;
        return nullptr;
    }
    if(bytes) *bytes = (int) g_font.size();
    return g_font.data();
}

int canvas_set_font_size(canvas_entry *e, float size)
{
    if(!e || !e->cv) return 0;
    if(size < 1.0f) size = 1.0f;
    if(size > 512.0f) size = 512.0f;

    int                  bytes = 0;
    const unsigned char *font  = canvas_font_data(&bytes);
    if(!font || bytes <= 0) return 0;
    if(!e->cv->set_font(font, bytes, size)) return 0;
    e->font_size = size;
    return 1;
}

void canvas_font_stats(char *out, int cap)
{
    if(!out || cap <= 0) return;
    out[0] = '\0';
    if(g_font.empty())
        std::snprintf(out, (size_t) cap, "无字体");
    else
        std::snprintf(out, (size_t) cap, "%s", g_font_path);
}

} /* namespace mini_ele */

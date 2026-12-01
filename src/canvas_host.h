// Canvas_host.h – Stage 14: The Bitmap Owner Behind<canvas>
// Why have a separate floor:
// - The element semantics of<canvas>belong to the JS layer (getContext/2D context object), and **bitmaps** belong to this layer;
// - The rendering of the page layer should place pixels on the box, but it should not include canvas_ity.hpp (160 KB template/inline code
// It will enter page_litehtml.cpp (both compilation time and size are not cost-effective), so only the opaque handle + get pixel are exposed here;
// - The JS layer needs to adjust dozens of methods for canvas_ity, so the canvas pointer is visible to it (a forward declaration is sufficient).
// Lifecycle: The entry is created by JS when getContext is called for the first time, and the key is the Lexbor node pointer; when the page is destroyed
// Canvas_forget_document Clear all at once (DOM Once it is gone, the node pointer will be dangling and must be cleared).
// Pixel format: RGBA8 non-premultiplied (consistent with canvas_ity 's get_image_data), row-major, stride = w*4.
// canvas_host.h —— 阶段14：<canvas> 背后的位图所有者
// 为什么单开一层：
// - <canvas> 的元素语义归 JS 层（getContext / 2D 上下文对象），**位图**归这一层；
// - 页面层的渲染要在盒子上贴像素，但它不应该 include canvas_ity.hpp（160 KB 的模板/内联代码
// 会进 page_litehtml.cpp，编译时间和体积都不划算），所以这里只暴露 opaque 句柄 + 取像素；
// - JS 层要调 canvas_ity 的几十个方法，所以 canvas 指针对它是可见的（前向声明就够）。
// 生命周期：entry 由 JS 第一次 getContext 时创建，键是 Lexbor 节点指针；页面销毁时
// canvas_forget_document 一次性清掉（DOM 一没，节点指针就悬空了，必须清）。
// 像素格式：RGBA8 非预乘（与 canvas_ity 的 get_image_data 一致），行优先、stride = w*4。
#ifndef WEBGLANCE_CANVAS_HOST_H
#define WEBGLANCE_CANVAS_HOST_H

#include <cstddef>

struct lxb_dom_node;
typedef struct lxb_dom_node lxb_dom_node_t;
struct lxb_html_document;
typedef struct lxb_html_document lxb_html_document_t;

namespace canvas_ity
{
class canvas;
}

namespace mini_ele
{

struct webgl_ctx;

struct canvas_entry
{
    lxb_dom_node_t      *node = nullptr;
    lxb_html_document_t *doc  = nullptr;
    canvas_ity::canvas  *cv   = nullptr;
    // Stage 62: Only 2D or WebGL can be selected for the same canvas
    // 阶段62：同一个 canvas 只能选 2D 或 WebGL
    webgl_ctx           *gl   = nullptr;
    int                  w    = 0;
    int                  h    = 0;
    // Cache a copy of RGBA. The rendering side takes it every frame. If the version hasn't changed, there's no need to copy it again.
    // 缓存一份 RGBA，渲染侧每帧来拿；version 没变就不用重新拷
    unsigned char       *rgba = nullptr;
    size_t               rgba_cap = 0;
    // Increment the counter on each drawing
    // 每次绘制计数加 1
    int                  version  = 0;
    // What version is this rgba from?
    // rgba 里这份是多少 version 的
    int                  read_version = -1;
    // Current font size of set_font; 0 indicates that it has not been set yet
    // 当前 set_font 的字号；0 表示还没设
    float                font_size = 10.0f;
};

// Width/height must be 1..32768 (hard limit of canvas_ity); out-of-bounds returns NULL and prints a line to stderr
// width/height 必须是 1..32768（canvas_ity 的硬限制）；越界返回 NULL 并打一行 stderr
canvas_entry *canvas_create(lxb_dom_node_t *node, lxb_html_document_t *doc, int width, int height);
canvas_entry *canvas_for(lxb_dom_node_t *node);
void          canvas_destroy(canvas_entry *e);
void          canvas_forget_document(lxb_html_document_t *doc);
// Stage 62: Attach the WebGL context to the canvas entry (the entry is responsible for destroying it).
// 阶段62：把 WebGL 上下文挂到 canvas entry 上（entry 负责销毁它）。
void          canvas_attach_webgl(canvas_entry *e, webgl_ctx *gl);

int  canvas_width(const canvas_entry *e);
int  canvas_height(const canvas_entry *e);
int  canvas_resize(canvas_entry *e, int width, int height);
// Content changed: The next time the rendering side fetches pixels, they will be copied again.
// 内容变了：渲染侧下一次取像素会重新拷
void canvas_touch(canvas_entry *e);

// Get pixels (RGBA8). The first call allocates a buffer and copies it from canvas_ity; if the version remains unchanged, it is reused.
// The returned pointer belongs to the entry. The caller is not allowed to free it or save it across frames.
// 取像素（RGBA8）。第一次调用会分配缓冲、从 canvas_ity 拷出来；version 没变就复用。
// 返回的指针归 entry 所有，调用方不许 free，也不能跨帧保存。
const unsigned char *canvas_pixels(canvas_entry *e, int *width, int *height);

// Enumeration (for rendering-side traversal). canvas_count is the current number of entries; canvas_at takes the i-th node associated with it.
// 枚举（渲染侧遍历用）。canvas_count 为当前 entry 数；canvas_at 取第 i 个与它的节点。
size_t        canvas_count();
canvas_entry *canvas_at(size_t i, lxb_dom_node_t **node);

// Font: canvas_ity Only"single TTF raw bytes + font size"are accepted (it does not parse ttc collections and has no font weight).
// Here, the first resolvable TrueType font is found according to the system candidate list, loaded once, and shared globally.
// Return not found NULL (At this point, fillText will silently not draw, and stderr will prompt once).
// 字体：canvas_ity 只接受"单个 TTF 的原始字节 + 字号"（它不解析 ttc 集合，也没有字重）。
// 这里按系统候选列表找第一个能解析的 TrueType 字体，一次加载、全局共用。
// 找不到返回 NULL（此时 fillText 会静默不画，stderr 会提示一次）。
const unsigned char *canvas_font_data(int *bytes);
// Set the font size for the entry (font remains unchanged). Returns 1 on success.
// 给 entry 设字号（字体不变）。返回 1 成功。
int  canvas_set_font_size(canvas_entry *e, float size);
// For diagnostic purposes: Which font file is currently in use?
// 诊断用：当前用的是哪个字体文件
void canvas_font_stats(char *out, int cap);

} /* namespace mini_ele */

#endif /* WEBGLANCE_CANVAS_HOST_H */

// Page_litehtml.cpp - Only C++ compiler (rule R2)
// Responsibilities: achieve sitehtml: document_container and translate layout results into drawing calls in render_olive.
// Rule R3: Colour bytes conversion is done only in cvt_color() of this document, with 0x AABBGGRR used elsewhere.
// page_litehtml.cpp —— 唯一的 C++ 编译单元（规矩 R2）
// 职责：实现 litehtml::document_container，把布局结果翻译成 render_olive 的绘制调用。
// 规矩 R3：颜色字节序转换只在本文件的 cvt_color() 里做，其它地方一律用 0xAABBGGRR。

#include "page.h"
#include "storage_win.h"
#include "net_win.h"
#include "js_dom.h"
#include "reflected_url.h"
// Phase 14: <canvas> bitmap registration form (page layer not include canvas_ity.hpp)
// 阶段14：<canvas> 位图注册表（page 层不 include canvas_ity.hpp）
#include "canvas_host.h"
// Stage 17 Film 26: Inline SVG Iconal rasterization
// 阶段17 第二十六片：内联 SVG 图标光栅化
#include "svg_host.h"
#include "lexbor_bridge.h"
#include "render_olive.h"
// Stage 24: Embedded Eruda 3.4.3 (DevTools panel)
// 阶段24：内嵌的 Eruda 3.4.3（DevTools 面板）
#include "eruda_asset.h"
// Phase 25/45: @font-face (Inline data URI and external URL fonts)
// 阶段25/45：@font-face（内联 data URI 与外部 URL 字体）
#include "font_face.h"
// Stage 47: Extra-chain resources SRI Validation
// 阶段47：外链资源 SRI 校验
#include "sri.h"
// Stage 49: frame sub-document char decoder
// 阶段49：iframe 子文档字符集解码
#include "text_encoding.h"

// Stage 17 Film 26: SVG The icon is to sequence the subtree back to independence SVG. Read Lexbor right here.
// Public C API (read-only, no third-party source code).
// 阶段17 第二十六片：SVG 图标要把 DOM 子树序列化回独立 SVG。这里直接读 Lexbor 的
// 公开 C API（只读，不碰第三方源码）。
#include <lexbor/dom/dom.h>
#include <lexbor/html/html.h>

#include <litehtml.h>
#include <litehtml/render_item.h>
#include <SDL3/SDL.h>

#include <cmath>
#include <cctype>
#include <climits>
#include <cstdlib>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>


using namespace litehtml;

namespace {

// Clearly supported subset: Element Plus / sure-admin colour and spacing CSS variable
// (`--el-color-primary`, `var(--el-menu-bg-color)`, upstream litehtml not recognized `var()`,
// If you do not expand, the entire statement will be discarded as an invalid value (checked, menu icon colours, theme colours).
// Expand the variable of the default file (first definition) here before CSS enter lithtml; `.dark` Waiting to overwrite
// Not as this engine is committed to light desktop slots only.
// 明确支持子集：Element Plus / pure-admin 的颜色与间距大量走 CSS 变量
// （`--el-color-primary`、`var(--el-menu-bg-color)`），上游 litehtml 不认 `var()`，
// 不展开就会把整条声明当非法值丢掉（选中态、菜单图标颜色、主题色全丢）。
// 这里在 CSS 进入 litehtml 之前把默认档（第一份定义）的变量展开；`.dark` 等后置覆盖
// 不参与，因为本引擎只承诺浅色桌面档。
inline std::string trim_copy(const std::string &s)
{
    size_t b = s.find_first_not_of(" \t\r\n");
    if(b == std::string::npos) return std::string();
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

// Collection from CSS text `--name: value`. The same variable only recognizes first appearance: The default slot is ahead,
// `.dark` / Component is partially covered behind, avoiding placing the value of the dark theme on a light colour page.
// 从 CSS 文本里收集 `--name: value`。同一变量只认第一次出现：默认档在前，
// `.dark` / 组件局部覆盖在后，避免把深色主题的值套到浅色页面上。
void collect_css_vars(const std::string &css, std::map<std::string, std::string> &vars)
{
    size_t i = 0;
    while((i = css.find("--", i)) != std::string::npos)
    {
        size_t name_start = i + 2;
        size_t name_end   = name_start;
        while(name_end < css.size() &&
              (std::isalnum((unsigned char) css[name_end]) || css[name_end] == '-' || css[name_end] == '_'))
            name_end++;
        if(name_end == name_start || name_end >= css.size() || css[name_end] != ':')
        {
            i = name_start;
            continue;
        }
        std::string name = css.substr(name_start, name_end - name_start);

        size_t v = name_end + 1;
        int    paren = 0;
        size_t e     = v;
        for(; e < css.size(); e++)
        {
            char c = css[e];
            if(c == '(') paren++;
            else if(c == ')') paren--;
            else if(paren <= 0 && (c == ';' || c == '}')) break;
        }
        if(vars.find(name) == vars.end())
        {
            std::string value = trim_copy(css.substr(v, e - v));
            if(!value.empty()) vars[name] = value;
        }
        i = e;
    }
}

// Expand `var(--x)` / `var(--x, fallback)`. Embedded values are spread by multiple wheels (maximum 8 rounds).
// 把 `var(--x)` / `var(--x, fallback)` 展开。嵌套值靠多轮展开（最多 8 轮）。
bool expand_css_vars_once(std::string &text, const std::map<std::string, std::string> &vars)
{
    bool   changed = false;
    size_t at      = 0;
    while((at = text.find("var(", at)) != std::string::npos)
    {
        size_t open = at + 4;
        int    depth = 1;
        size_t i     = open;
        for(; i < text.size() && depth > 0; i++)
        {
            if(text[i] == '(') depth++;
            else if(text[i] == ')') depth--;
        }
        // Brackets don't match. Give it to litehtml.
        // 括号不配，交给 litehtml 当非法值
        if(depth != 0) break;
        std::string inside = text.substr(open, i - 1 - open);
        size_t      comma  = inside.find(',');
        std::string name   = trim_copy(comma == std::string::npos ? inside : inside.substr(0, comma));
        std::string value;
        auto        it = vars.find(name);
        if(it != vars.end()) value = it->second;
        else if(comma != std::string::npos) value = trim_copy(inside.substr(comma + 1));
        if(value.empty())
        {
            at = i;
            continue;
        }
        text.replace(at, i - at, value);
        changed = true;
        at += value.size();
    }
    return changed;
}

void resolve_css_vars(std::string &text, std::map<std::string, std::string> &vars)
{
    collect_css_vars(text, vars);
    for(int pass = 0; pass < 8; pass++)
        if(!expand_css_vars_once(text, vars)) break;
}

// Web_color Unique internal format (only conversion point of rule R3)
// web_color → 内部统一格式（规矩 R3 的唯一转换点）
inline uint32_t cvt_color(const web_color &c)
{
    return MKE_RGBA(c.red, c.green, c.blue, c.alpha);
}

// Text-shadow first: x / y / blur / color. returns the value indicating availability;
// Use_current indicates that the colour is written in the color of the body.
// text-shadow 的第一条：x / y / blur / color。返回值表示是否可用；
// use_current 表示颜色写了 currentColor，由调用方填正文颜色。
inline bool parse_text_shadow(const std::string &shadow, int &dx, int &dy, float &blur,
                              web_color &color, bool &use_current)
{
    dx = dy = 0;
    blur    = 0.0f;
    use_current = false;
    color       = web_color(0, 0, 0, 255);

    std::vector<std::string> tokens;
    std::string              cur;
    int                      depth = 0;
    for(char ch : shadow)
    {
        if(ch == '(') depth++;
        if(ch == ')') depth--;
        if(depth == 0 && ch == ',') break;
        if(depth == 0 && std::isspace((unsigned char) ch))
        {
            if(!cur.empty()) { tokens.push_back(cur); cur.clear(); }
        } else
        {
            cur += ch;
        }
    }
    if(!cur.empty()) tokens.push_back(cur);

    std::vector<float> lens;
    bool               color_ok = false;
    for(const std::string &t : tokens)
    {
        if(!t.empty() && (std::isdigit((unsigned char) t[0]) || t[0] == '-' || t[0] == '+' || t[0] == '.'))
        {
            lens.push_back((float) std::atof(t.c_str()));
            continue;
        }
        std::string low;
        for(char ch : t) low += (char) std::tolower((unsigned char) ch);
        if(low.rfind("rgba(", 0) == 0 || low.rfind("rgb(", 0) == 0)
        {
            float       v[4] = {0, 0, 0, 1};
            int         n    = 0;
            std::string nums;
            for(char ch : t)
            {
                if(ch == '(') { nums.clear(); continue; }
                if(ch == ')' || ch == ',')
                {
                    if(!nums.empty() && n < 4) { v[n++] = (float) std::atof(nums.c_str()); nums.clear(); }
                    continue;
                }
                nums += ch;
            }
            if(!nums.empty() && n < 4) v[n++] = (float) std::atof(nums.c_str());
            float a = (n >= 4) ? v[3] : 1.0f;
            if(a > 1.0f) a /= 255.0f;
            color    = web_color((byte) v[0], (byte) v[1], (byte) v[2], (byte) (a * 255.0f));
            color_ok = true;
            continue;
        }
        if(!t.empty() && t[0] == '#')
        {
            std::string h = t.substr(1);
            if(h.size() == 3)
                h = std::string(1, h[0]) + h[0] + std::string(1, h[1]) + h[1] + std::string(1, h[2]) + h[2];
            if(h.size() >= 6)
            {
                unsigned r = (unsigned) std::strtoul(h.substr(0, 2).c_str(), nullptr, 16);
                unsigned g = (unsigned) std::strtoul(h.substr(2, 2).c_str(), nullptr, 16);
                unsigned b = (unsigned) std::strtoul(h.substr(4, 2).c_str(), nullptr, 16);
                unsigned a = h.size() >= 8 ? (unsigned) std::strtoul(h.substr(6, 2).c_str(), nullptr, 16) : 255;
                color      = web_color((byte) r, (byte) g, (byte) b, (byte) a);
                color_ok   = true;
            }
            continue;
        }
        if(low == "black") { color = web_color(0, 0, 0, 255); color_ok = true; }
        else if(low == "white") { color = web_color(255, 255, 255, 255); color_ok = true; }
        else if(low == "transparent") { color = web_color(0, 0, 0, 0); color_ok = true; }
        else if(low == "currentcolor") { use_current = true; color_ok = true; }
    }
    if(!color_ok || lens.size() < 2) return false;
    dx   = (int) lens[0];
    dy   = (int) lens[1];
    blur = lens.size() > 2 ? std::max(0.0f, lens[2]) : 0.0f;
    return true;
}

// Background_layer Four rounded angles for rasters render_corner [4] (order: top left/ top right/ bottom right/ bottom left)
// background_layer 的四个圆角 → 光栅层需要的 render_corner[4]（顺序：左上/右上/右下/左下）
inline void layer_corners(const background_layer &layer, render_corner cs[4])
{
    cs[0].rx = (float) layer.border_radius.top_left_x.value();
    cs[0].ry = (float) layer.border_radius.top_left_y.value();
    cs[1].rx = (float) layer.border_radius.top_right_x.value();
    cs[1].ry = (float) layer.border_radius.top_right_y.value();
    cs[2].rx = (float) layer.border_radius.bottom_right_x.value();
    cs[2].ry = (float) layer.border_radius.bottom_right_y.value();
    cs[3].rx = (float) layer.border_radius.bottom_left_x.value();
    cs[3].ry = (float) layer.border_radius.bottom_left_y.value();
}

std::string read_text_file(const std::string &path)
{
    std::ifstream f(path, std::ios::binary);
    if(!f.is_open()) return std::string();
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

bool file_exists(const std::string &path)
{
    std::ifstream f(path, std::ios::binary);
    return f.is_open();
}

// Stage 49: frame's layout.
// Litehtml only label recognition is available upstream, there is no frame element; a replacement element is added here:
// - Default 300x150, width/head properties map to CSS dimensions;
// - The actual sub-document is rendered from the page layer into this content box.
// Do not change deps/litehtml: by document_container * create_element returning to our own class.
// 阶段49：iframe 的布局替身。
// litehtml 上游只有标签识别，没有 iframe 元素；这里补一个"替换元素"：
// - 默认 300x150，width/height 属性能映射成 CSS 尺寸；
// - 本身不画子内容，真正的子文档由 page 层渲染到这个内容盒里。
// 不改 deps/litehtml：通过 document_container::create_element 返回我们自己的类。
class el_iframe : public html_tag
{
  public:
    explicit el_iframe(const document::ptr &doc) : html_tag(doc)
    {
        m_css.set_display(display_inline_block);
    }

    bool is_replaced() const override { return true; }

    void parse_attributes() override
    {
        const char *str = get_attr("width");
        if(str && str[0]) map_to_dimension_property(_width_, str);
        str = get_attr("height");
        if(str && str[0]) map_to_dimension_property(_height_, str);
    }

    void get_content_size(size &sz, pixel_t /*max_width*/) override
    {
        sz.width  = 300;
        sz.height = 150;
        const char *str = get_attr("width");
        if(str && str[0] && str[std::strlen(str) - 1] != '%')
        {
            int v = std::atoi(str);
            if(v > 0) sz.width = v;
        }
        str = get_attr("height");
        if(str && str[0] && str[std::strlen(str) - 1] != '%')
        {
            int v = std::atoi(str);
            if(v > 0) sz.height = v;
        }
    }
};

class olive_container : public document_container
{
  public:
    bool is_dark_mode() const override
    {
        return SDL_GetSystemTheme() == SDL_SYSTEM_THEME_DARK;
    }

    render_ctx_t *ctx          = nullptr;
    int            viewport_w  = 800;
    int            viewport_h  = 600;
    std::string    base_dir;
    std::string    font_path;
    std::string    font_family = "Microsoft YaHei";
    int            default_font_size = 16;
    // Stage 4: Scroll offset of the document level. litehtml's on_scroll just overflow rolling packaging,
    // The entire page has to be rolled by itself -- so the document coordinates are drawn uniformly and then added back to the hit test.
    // 阶段4：文档级滚动偏移。litehtml 的 on_scroll 只管 overflow 滚动容器，
    // 整页滚动得自己做——所以绘制时统一把文档坐标抬上去，命中测试时再加回来。
    int            scroll_y = 0;
    // Stage 34: `<a href>` Click to transfer to JS Layer (decomposition relative address, equivalent document); empty = page not yet built engine
    // 阶段34：`<a href>` 点击转给 JS 层（解析相对地址、判同文档）；空 = 页面还没建引擎
    mini_ele::js_engine *js = nullptr;
    // Lethtml tells us by set_cursor that the main cycle changes the mouse shape by telling us the current CSS cursor
    // litehtml 通过 set_cursor 告诉我们当前 CSS cursor，主循环据此换鼠标形状
    std::string    cursor;

    std::map<std::string, render_font_t *>  fonts;
    std::map<std::string, render_image_t *> images;
    // Multiple stylesheets on the same page share a variable table: the default slot is defined for the first time.
    // 同一页面的多份样式表共用一份变量表：默认档第一次定义为准。
    std::map<std::string, std::string> css_vars;
    // Stage 47: <link integrity> Verify to return to Lexbor tree to find the corresponding link node;
    // By page_create hanging in after resolution, not in consainer own.
    // 阶段47：<link integrity> 校验要回到 Lexbor 树上找对应 link 节点；
    // 由 page_create 在解析完成后挂进来，不在 container 里 own。
    lxb_html_document_t *lex_doc = nullptr;

    ~olive_container() override
    {
        for(auto &kv : fonts)
        {
            render_font_free(kv.second);
        }
        for(auto &kv : images)
        {
            render_image_free(kv.second);
        }
    }

    // Stage 25: Font Cache Key from"The character: the word"renewal"to"family"list:"The character: the word"gravity: the registry"
    // The Registrar (font_face_generation) has changed, and a new @font-face has been registered on the Note page.
    // The old key doesn't work. It doesn't have to be cleaned up.
    // 阶段25：字体缓存键从"字号:字重"扩成"family 列表:字号:字重:注册代"。
    // 注册代（font_face_generation）一变，说明页面又登记了新的 @font-face，
    // 老的键自然失效，不需要挨个去清。
    render_font_t *font_for(const char *family, int size_px, int bold)
    {
        std::string fam = family ? family : "";
        char        tail[64];
        std::snprintf(tail, sizeof(tail), ":%d:%d:g%d", size_px, bold, font_face_generation());
        std::string key = fam + tail;
        auto it = fonts.find(key);
        if(it != fonts.end()) return it->second;

        render_font_t *f = nullptr;

        // Family list previously to try after: hit @font-face with memory fonts, without system fonts
        // family 列表从前到后试：命中 @font-face 就用内存字体，没有就走系统字体
        size_t start = 0;
        while(start <= fam.size() && !f)
        {
            size_t comma = fam.find(',', start);
            std::string cand = fam.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
            const unsigned char *bytes = nullptr;
            int                  len   = 0;
            if(font_face_lookup(cand.c_str(), &bytes, &len) && bytes && len > 0)
            {
                std::string mem_key = "face:" + std::string(cand);
                f = render_font_load_memory(mem_key.c_str(), bytes, (size_t) len, size_px, bold);
            }
            if(comma == std::string::npos) break;
            start = comma + 1;
        }
        if(!f)
        {
            f = render_font_load(font_path.empty() ? nullptr : font_path.c_str(), size_px, bold);
            if(!f) std::fprintf(stderr, "[page] 字号 %d 的字体创建失败\n", size_px);
        }
        fonts[key] = f;
        return f;
    }

    std::string resolve_url(const char *src, const char *baseurl) const
    {
        if(!src) return std::string();
        std::string s(src);
        // Stage 17, 36: URL.createObjectURL to local File 's object URL.
        // Do not realize the blob registration form, return the Mini- file:///C:/... directly to the cost path.
        // 阶段17 第三十六片：URL.createObjectURL 给本地 File 的 object URL。
        // 不实现 blob 注册表，直接把 mini-file:///C:/... 还原成本地路径。
        if(s.rfind("mini-file:///", 0) == 0)
        {
            std::string path = s.substr(13);
            for(size_t i = 0; i < path.size(); i++)
                if(path[i] == '/') path[i] = '\\';
            return path;
        }
        if(s.rfind("http://", 0) == 0 || s.rfind("https://", 0) == 0 || s.rfind("data:", 0) == 0)
        {
            // Absolute network resources are directly downstream (photo/ HTTP bytes supported)
            // 绝对网络资源直接交给下游（图片/HTTP 取字节已支持）
            return s;
        }
        std::string dir = base_dir;
        if(baseurl && baseurl[0])
        {
            std::string b(baseurl);
            size_t      slash = b.find_last_of("/\\");
            if(slash != std::string::npos) dir = b.substr(0, slash);
        }
        if(dir.empty()) return s;
        // Stage 37: HTTP The root path in the document is to be spelled back to origin, rather than after the current directory.
        // Example: Page http://host/a/b.html +"/ x.png"→ http://host/x.png。
        // 阶段37：HTTP 文档里的根路径要拼回 origin，而不是拼到当前目录后。
        // 例：页面 http://host/a/b.html + "/x.png" → http://host/x.png。
        const bool http_dir = dir.compare(0, 7, "http://") == 0 || dir.compare(0, 8, "https://") == 0;
        if(http_dir)
        {
            if(s.size() > 1 && s[0] == '/' && s[1] == '/')
            {
                size_t scheme = dir.find("://");
                return (scheme == std::string::npos ? std::string("http:") : dir.substr(0, scheme + 1)) + s;
            }
            if(!s.empty() && s[0] == '/')
            {
                size_t scheme = dir.find("://");
                size_t slash  = (scheme == std::string::npos) ? std::string::npos : dir.find('/', scheme + 3);
                std::string   origin = (slash == std::string::npos) ? dir : dir.substr(0, slash);
                return origin + s;
            }
            return dir + "/" + s;
        }
        if(s.size() > 1 && (s[0] == '/' || s[0] == '\\')) return dir + s;
        return dir + "/" + s;
    }

    /* ---------------- 字体 ---------------- */

    uint_ptr create_font(const font_description &descr, const document *, litehtml::font_metrics *fm) override
    {
        int size = (int) std::round(descr.size.value());
        if(size <= 0) size = default_font_size;
        int bold = descr.weight >= 600 ? 1 : 0;

        render_font_t *f = font_for(descr.family.c_str(), size, bold);
        if(!f) return 0;

        if(fm)
        {
            render_font_metrics m{};
            render_font_get_metrics(f, &m);
            fm->font_size   = size;
            fm->ascent      = m.ascent;
            fm->descent     = m.descent;
            fm->height      = m.height;
            fm->x_height    = m.x_height;
            fm->ch_width    = m.ch_width;
            fm->draw_spaces = m.draw_spaces != 0;
        }
        return (uint_ptr) f;
    }

    void delete_font(uint_ptr) override
    {
        // Fonts are cached by consainer and uniformly released when parsed (rule R11)
        // 字体由 container 缓存并在析构时统一释放（规矩 R11）
    }

    pixel_t text_width(const char *text, uint_ptr hFont) override
    {
        render_font_t *f = (render_font_t *) hFont;
        if(!f || !text) return 0;
        return (pixel_t) render_text_width(f, text);
    }

    pixel_t text_width_with_letter_spacing(const char *text, uint_ptr hFont, pixel_t spacing) override
    {
        render_font_t *f = (render_font_t *) hFont;
        if(!f || !text) return 0;
        return (pixel_t) render_text_width_spacing(f, text, (float) spacing);
    }

    void draw_text(uint_ptr hdc, const char *text, uint_ptr hFont, web_color color, const position &pos) override
    {
        render_ctx_t  *c = (render_ctx_t *) hdc;
        render_font_t *f = (render_font_t *) hFont;
        if(!c || !f || !text) return;

        render_font_metrics m{};
        render_font_get_metrics(f, &m);

        // R4:litehtml to top of line box, baseline = top + ascent
        // 规矩 R4：litehtml 给的是行盒顶边，基线 = 顶边 + ascent
        int baseline = (int) pos.y - scroll_y + m.ascent;
        int x        = (int) pos.x;
        render_draw_text(c, f, text, x, baseline, cvt_color(color));
    }

    void draw_text_with_style(uint_ptr hdc, const char *text, uint_ptr hFont, web_color color,
                              const position &pos, pixel_t spacing, const std::string &shadow) override
    {
        render_ctx_t  *c = (render_ctx_t *) hdc;
        render_font_t *f = (render_font_t *) hFont;
        if(!c || !f || !text) return;

        render_font_metrics m{};
        render_font_get_metrics(f, &m);
        int baseline = (int) pos.y - scroll_y + m.ascent;
        int x        = (int) pos.x;

        int       dx = 0, dy = 0;
        float     blur = 0.0f;
        web_color sc;
        bool      use_current = false;
        if(!shadow.empty() && parse_text_shadow(shadow, dx, dy, blur, sc, use_current))
        {
            if(use_current) sc = color;
            if(sc.alpha > 0)
            {
                int sx = x + dx;
                int sy = baseline + dy;
                if(blur <= 0.0f)
                {
                    render_draw_text_spaced(c, f, text, sx, sy, cvt_color(sc), (float) spacing);
                } else
                {
                    int   r = (int) (blur * 0.5f);
                    if(r < 1) r = 1;
                    uint32_t base = cvt_color(sc);
                    // 9 close to a soft shadow: centre heavy, outer circle light, avoid whole hard edge
                    // 9 点近似软阴影：中心重、外圈轻，避免整块硬边
                    for(int j = -1; j <= 1; j++)
                        for(int i = -1; i <= 1; i++)
                        {
                            uint32_t cc = base;
                            int      a  = (int) ((base >> 24) & 0xFFu);
                            int      w  = (i == 0 && j == 0) ? 110 : 35;
                            int      na = (a * w) / 255;
                            cc          = (cc & 0x00FFFFFFu) | ((uint32_t) na << 24);
                            render_draw_text_spaced(c, f, text, sx + i * r, sy + j * r, cc,
                                                    (float) spacing);
                        }
                }
            }
        }
        render_draw_text_spaced(c, f, text, x, baseline, cvt_color(color), (float) spacing);
    }

    /* ---------------- 背景 / 边框 ---------------- */

    void draw_solid_fill(uint_ptr hdc, const background_layer &layer, const web_color &color) override
    {
        render_ctx_t *c = (render_ctx_t *) hdc;
        if(!c) return;
        if(color.alpha == 0) return;

        int x = (int) layer.border_box.x;
        int y = (int) layer.border_box.y - scroll_y;
        int w = (int) layer.border_box.width;
        int h = (int) layer.border_box.height;
        if(w <= 0 || h <= 0) return;

        // Query: set WEBGLANCE_TRACE_FILL =1 to print boxes and colours for each solid filling
        // 排查用：设 WEBGLANCE_TRACE_FILL=1 打印每次实心填充的盒子与颜色
        if(std::getenv("WEBGLANCE_TRACE_FILL"))
        {
            std::fprintf(stderr, "[fill] box=(%d,%d %dx%d) clip=(%d,%d %dx%d) color=%02X%02X%02X%02X\n", x, y, w, h,
                         (int) layer.clip_box.x, (int) layer.clip_box.y - scroll_y, (int) layer.clip_box.width,
                         (int) layer.clip_box.height, color.red, color.green, color.blue, color.alpha);
        }

        render_corner cs[4];
        layer_corners(layer, cs);

        render_push_clip(c, (int) layer.clip_box.x, (int) layer.clip_box.y - scroll_y, (int) layer.clip_box.width,
                         (int) layer.clip_box.height);
        render_fill_rounded_rect(c, x, y, w, h, cs, cvt_color(color));
        render_pop_clip(c);
    }

    void draw_box_shadow(uint_ptr hdc, const background_layer &layer, const std::string &shadow) override
    {
        render_ctx_t *c = (render_ctx_t *) hdc;
        if(!c || shadow.empty() || layer.opacity <= 0.0f) return;

        if(std::getenv("WEBGLANCE_TRACE_SHADOW"))
            std::fprintf(stderr, "[shadow] '%s' box=(%d,%d %dx%d)\n", shadow.c_str(),
                         (int) layer.border_box.x, (int) layer.border_box.y - scroll_y,
                         (int) layer.border_box.width, (int) layer.border_box.height);

        // The first of the shadows only: x / y / blur / spread+ colours. Comma multiple shadows, innet skip.
        // Blur uses an 8-layer concentric rectangular approximation: the centre is stacked to the 8th layer, and the edges are reduced to the layer.
        // 只做外阴影的第一条：x / y / blur / spread + 颜色。逗号多阴影、inset 跳过。
        // blur 用 8 层同心圆角矩形近似：中心叠满 8 层，边缘逐层减少。
        std::vector<std::string> tokens;
        std::string              cur;
        int                      depth = 0;
        for(char ch : shadow)
        {
            if(ch == '(') depth++;
            if(ch == ')') depth--;
            if(depth == 0 && ch == ',') break;
            if(depth == 0 && std::isspace((unsigned char) ch))
            {
                if(!cur.empty()) { tokens.push_back(cur); cur.clear(); }
            } else
            {
                cur += ch;
            }
        }
        if(!cur.empty()) tokens.push_back(cur);

        std::vector<float> lens;
        web_color          color(0, 0, 0, 0);
        bool               color_ok = false;
        bool               inset = false;
        for(const std::string &t : tokens)
        {
            if(t == "inset") { inset = true; continue; }
            if(!t.empty() && (std::isdigit((unsigned char) t[0]) || t[0] == '-' || t[0] == '+' || t[0] == '.'))
            {
                lens.push_back((float) std::atof(t.c_str()));
                continue;
            }
            std::string low;
            for(char ch : t) low += (char) std::tolower((unsigned char) ch);
            if(low.rfind("rgba(", 0) == 0 || low.rfind("rgb(", 0) == 0)
            {
                float v[4] = {0, 0, 0, 1};
                int   n    = 0;
                std::string nums;
                for(char ch : t)
                {
                    if(ch == '(') { nums.clear(); continue; }
                    if(ch == ')' || ch == ',')
                    {
                        if(!nums.empty() && n < 4) { v[n++] = (float) std::atof(nums.c_str()); nums.clear(); }
                        continue;
                    }
                    nums += ch;
                }
                if(!nums.empty() && n < 4) v[n++] = (float) std::atof(nums.c_str());
                float a = (n >= 4) ? v[3] : 1.0f;
                if(a > 1.0f) a /= 255.0f;
                color = web_color((byte) v[0], (byte) v[1], (byte) v[2], (byte) (a * 255.0f));
                color_ok = true;
                continue;
            }
            if(!t.empty() && t[0] == '#')
            {
                std::string h = t.substr(1);
                if(h.size() == 3) h = std::string(1, h[0]) + h[0] + std::string(1, h[1]) + h[1] + std::string(1, h[2]) + h[2];
                if(h.size() >= 6)
                {
                    unsigned r = (unsigned) std::strtoul(h.substr(0, 2).c_str(), nullptr, 16);
                    unsigned g = (unsigned) std::strtoul(h.substr(2, 2).c_str(), nullptr, 16);
                    unsigned b = (unsigned) std::strtoul(h.substr(4, 2).c_str(), nullptr, 16);
                    unsigned a = h.size() >= 8 ? (unsigned) std::strtoul(h.substr(6, 2).c_str(), nullptr, 16) : 255;
                    color = web_color((byte) r, (byte) g, (byte) b, (byte) a);
                    color_ok = true;
                }
                continue;
            }
            if(low == "black") { color = web_color(0, 0, 0, 255); color_ok = true; }
            else if(low == "white") { color = web_color(255, 255, 255, 255); color_ok = true; }
            else if(low == "transparent") { color = web_color(0, 0, 0, 0); color_ok = true; }
        }
        if(inset || !color_ok || lens.size() < 2 || color.alpha == 0) return;

        float dx = lens[0], dy = lens[1];
        float blur   = lens.size() > 2 ? std::max(0.0f, lens[2]) : 0.0f;
        float spread = lens.size() > 3 ? lens[3] : 0.0f;

        int x = (int) layer.border_box.x + (int) dx;
        int y = (int) layer.border_box.y - scroll_y + (int) dy;
        int w = (int) layer.border_box.width;
        int h = (int) layer.border_box.height;
        if(w <= 0 || h <= 0) return;

        uint32_t rgb = ((unsigned) color.blue << 16) | ((unsigned) color.green << 8) | (unsigned) color.red;
        float    base_alpha = color.alpha * layer.opacity;

        // The whole shadow of the real box-shadow will be covered by the background of the elements.
        // And we're not off the screen, and the whole piece leaves a gray piece on the transparency element (e.g. tab).
        // 只画盒子外侧的环带：真实 box-shadow 的整块阴影会被元素背景盖住，
        // 而我们没有离屏层，画整块会在透明元素（如 tab）上留下灰块。
        int rings = blur > 0.0f ? 8 : 1;
        for(int i = rings - 1; i >= 0; i--)
        {
            float g_outer = spread + (blur > 0.0f ? blur * ((float) (i + 1) / (float) rings) : 0.0f);
            float g_inner = (rings == 1) ? 0.0f
                                         : spread + (blur > 0.0f ? blur * ((float) i / (float) rings) : 0.0f);
            int   o0 = (int) (g_outer + 0.5f);
            int   o1 = (int) (g_inner + 0.5f);
            if(o0 <= o1) continue;

            int thick = o0 - o1;
            int sx    = x - o0;
            int sy    = y - o0;
            int sw    = w + o0 * 2;
            int sh    = h + o0 * 2;
            uint32_t alpha = (uint32_t) (base_alpha * ((float) (rings - i) / (float) rings));
            if(rings == 1) alpha = (uint32_t) base_alpha;
            uint32_t col = (alpha << 24) | rgb;

            // Top edge of the box
            // 盒子顶边
            render_fill_rect(c, sx, sy, sw, thick, col);
            // Bottom edge of the box
            // 盒子底边
            render_fill_rect(c, sx, y + h + o1, sw, thick, col);
            // Left edge of the box
            // 盒子左边
            render_fill_rect(c, sx, sy, thick, sh, col);
            // Right edge of the box
            // 盒子右边
            render_fill_rect(c, x + w + o1, sy, thick, sh, col);
        }
    }

    void draw_outline(uint_ptr hdc, const background_layer &layer, const std::string &outline,
                      const std::string &offset_text) override
    {
        render_ctx_t *c = (render_ctx_t *) hdc;
        if(!c || outline.empty() || layer.opacity <= 0.0f) return;

        std::vector<std::string> tokens;
        std::string              cur;
        int                      depth = 0;
        for(char ch : outline)
        {
            if(ch == '(') depth++;
            if(ch == ')') depth--;
            if(depth == 0 && std::isspace((unsigned char) ch))
            {
                if(!cur.empty()) { tokens.push_back(cur); cur.clear(); }
            } else
            {
                cur += ch;
            }
        }
        if(!cur.empty()) tokens.push_back(cur);

        float    width = 0.0f;
        web_color color(0, 0, 0, 0);
        bool     color_ok = false;
        bool     solid    = false;
        bool     none     = false;
        for(const std::string &t : tokens)
        {
            if(!t.empty() && (std::isdigit((unsigned char) t[0]) || t[0] == '-' || t[0] == '+' || t[0] == '.'))
            {
                width = (float) std::atof(t.c_str());
                continue;
            }
            std::string low;
            for(char ch : t) low += (char) std::tolower((unsigned char) ch);
            if(low == "none" || low == "hidden") { none = true; continue; }
            if(low == "solid") { solid = true; continue; }
            if(low == "dashed" || low == "dotted") { solid = true; continue; }
            if(low.rfind("rgba(", 0) == 0 || low.rfind("rgb(", 0) == 0)
            {
                float v[4] = {0, 0, 0, 1};
                int   n    = 0;
                std::string nums;
                for(char ch : t)
                {
                    if(ch == '(') { nums.clear(); continue; }
                    if(ch == ')' || ch == ',')
                    {
                        if(!nums.empty() && n < 4) { v[n++] = (float) std::atof(nums.c_str()); nums.clear(); }
                        continue;
                    }
                    nums += ch;
                }
                if(!nums.empty() && n < 4) v[n++] = (float) std::atof(nums.c_str());
                float a = (n >= 4) ? v[3] : 1.0f;
                if(a > 1.0f) a /= 255.0f;
                color = web_color((byte) v[0], (byte) v[1], (byte) v[2], (byte) (a * 255.0f));
                color_ok = true;
                continue;
            }
            if(!t.empty() && t[0] == '#')
            {
                std::string h = t.substr(1);
                if(h.size() == 3) h = std::string(1, h[0]) + h[0] + std::string(1, h[1]) + h[1] + std::string(1, h[2]) + h[2];
                if(h.size() >= 6)
                {
                    unsigned r = (unsigned) std::strtoul(h.substr(0, 2).c_str(), nullptr, 16);
                    unsigned g = (unsigned) std::strtoul(h.substr(2, 2).c_str(), nullptr, 16);
                    unsigned b = (unsigned) std::strtoul(h.substr(4, 2).c_str(), nullptr, 16);
                    unsigned a = h.size() >= 8 ? (unsigned) std::strtoul(h.substr(6, 2).c_str(), nullptr, 16) : 255;
                    color = web_color((byte) r, (byte) g, (byte) b, (byte) a);
                    color_ok = true;
                }
                continue;
            }
            if(low == "black") { color = web_color(0, 0, 0, 255); color_ok = true; }
            else if(low == "white") { color = web_color(255, 255, 255, 255); color_ok = true; }
            else if(low == "transparent") { color = web_color(0, 0, 0, 0); color_ok = true; }
        }
        if(none || !solid || !color_ok || width <= 0.0f || color.alpha == 0) return;

        float offset = 0.0f;
        std::string off = offset_text;
        while(!off.empty() && std::isspace((unsigned char) off.back())) off.pop_back();
        if(!off.empty() && off.size() > 2 && off.substr(off.size() - 2) == "px")
            offset = (float) std::atof(off.substr(0, off.size() - 2).c_str());
        int t = std::max(1, (int) (width + 0.5f));
        int x = (int) layer.border_box.x;
        int y = (int) layer.border_box.y - scroll_y;
        int w = (int) layer.border_box.width;
        int h = (int) layer.border_box.height;
        int o = (int) offset;
        int ox = x - o - t;
        int oy = y - o - t;
        int ow = w + 2 * (t + o);
        int oh = h + 2 * (t + o);
        if(ow <= 0 || oh <= 0) return;

        uint32_t rgb = ((unsigned) color.blue << 16) | ((unsigned) color.green << 8) | (unsigned) color.red;
        uint32_t alpha = (uint32_t) (color.alpha * layer.opacity);
        uint32_t col = (alpha << 24) | rgb;
        // Top edge of the box
        // 盒子顶边
        render_fill_rect(c, ox, oy, ow, t, col);
        // Bottom edge of the box
        // 盒子底边
        render_fill_rect(c, ox, y + h + o, ow, t, col);
        // Left edge of the box
        // 盒子左边
        render_fill_rect(c, ox, oy, t, oh, col);
        // Right edge of the box
        // 盒子右边
        render_fill_rect(c, x + w + o, oy, t, oh, col);
    }

    void draw_borders(uint_ptr hdc, const borders &borders, const position &draw_pos, bool /*root*/) override
    {
        render_ctx_t *c = (render_ctx_t *) hdc;
        if(!c) return;

        int lw = (int) borders.left.width;
        int tw = (int) borders.top.width;
        int rw = (int) borders.right.width;
        int bw = (int) borders.bottom.width;
        if(lw <= 0 && tw <= 0 && rw <= 0 && bw <= 0) return;

        int x = (int) draw_pos.x;
        int y = (int) draw_pos.y - scroll_y;
        int w = (int) draw_pos.width;
        int h = (int) draw_pos.height;

        // The four-point round has been calculated before the callback.
        // litehtml 在调用本回调前已经把四角圆角算好（见 html_tag.cpp 里 bdr.radius 的赋值）
        render_corner cs[4];
        cs[0].rx = (float) borders.radius.top_left_x.value();
        cs[0].ry = (float) borders.radius.top_left_y.value();
        cs[1].rx = (float) borders.radius.top_right_x.value();
        cs[1].ry = (float) borders.radius.top_right_y.value();
        cs[2].rx = (float) borders.radius.bottom_right_x.value();
        cs[2].ry = (float) borders.radius.bottom_right_y.value();
        cs[3].rx = (float) borders.radius.bottom_left_x.value();
        cs[3].ry = (float) borders.radius.bottom_left_y.value();

        bool rounded = cs[0].rx > 0.0f || cs[0].ry > 0.0f || cs[1].rx > 0.0f || cs[1].ry > 0.0f ||
                       cs[2].rx > 0.0f || cs[2].ry > 0.0f || cs[3].rx > 0.0f || cs[3].ry > 0.0f;

        render_push_clip(c, x, y, w, h);
        if(rounded)
        {
            render_stroke_rounded_borders(c, x, y, w, h, lw, tw, rw, bw, cs, cvt_color(borders.left.color),
                                          cvt_color(borders.top.color), cvt_color(borders.right.color),
                                          cvt_color(borders.bottom.color));
        } else
        {
            render_stroke_sides(c, x, y, w, h, lw, tw, rw, bw, cvt_color(borders.left.color),
                                cvt_color(borders.top.color), cvt_color(borders.right.color),
                                cvt_color(borders.bottom.color));
        }
        render_pop_clip(c);
    }

    // Converts the typehtml ' color_points into a grid layer's stop array (Colour conversion only here, R3)
    // 把 litehtml 的 color_points 转成光栅层的 stop 数组（颜色转换只在这里做，规矩 R3）
    static void build_stops(const std::vector<background_layer::color_point> &pts,
                            std::vector<render_gradient_stop>                &out)
    {
        out.clear();
        out.reserve(pts.size());
        for(const auto &cp : pts)
        {
            render_gradient_stop s;
            s.offset = cp.offset;
            s.color  = cvt_color(cp.color);
            out.push_back(s);
        }
    }

    void draw_linear_gradient(uint_ptr hdc, const background_layer &layer,
                              const background_layer::linear_gradient &gradient) override
    {
        render_ctx_t *c = (render_ctx_t *) hdc;
        if(!c || gradient.color_points.empty()) return;

        std::vector<render_gradient_stop> stops;
        build_stops(gradient.color_points, stops);

        int x = (int) layer.border_box.x;
        int y = (int) layer.border_box.y - scroll_y;
        int w = (int) layer.border_box.width;
        int h = (int) layer.border_box.height;
        if(w <= 0 || h <= 0) return;

        render_corner cs[4];
        layer_corners(layer, cs);

        render_push_clip(c, (int) layer.clip_box.x, (int) layer.clip_box.y - scroll_y, (int) layer.clip_box.width,
                         (int) layer.clip_box.height);
        render_fill_linear_gradient(c, x, y, w, h, cs, gradient.start.x, gradient.start.y - scroll_y, gradient.end.x,
                                    gradient.end.y - scroll_y, stops.data(), (int) stops.size());
        render_pop_clip(c);
    }

    void draw_radial_gradient(uint_ptr hdc, const background_layer &layer,
                              const background_layer::radial_gradient &gradient) override
    {
        render_ctx_t *c = (render_ctx_t *) hdc;
        if(!c || gradient.color_points.empty()) return;

        std::vector<render_gradient_stop> stops;
        build_stops(gradient.color_points, stops);

        int x = (int) layer.border_box.x;
        int y = (int) layer.border_box.y - scroll_y;
        int w = (int) layer.border_box.width;
        int h = (int) layer.border_box.height;
        if(w <= 0 || h <= 0) return;

        render_corner cs[4];
        layer_corners(layer, cs);

        render_push_clip(c, (int) layer.clip_box.x, (int) layer.clip_box.y - scroll_y, (int) layer.clip_box.width,
                         (int) layer.clip_box.height);
        render_fill_radial_gradient(c, x, y, w, h, cs, gradient.position.x, gradient.position.y - scroll_y,
                                    gradient.radius.x, gradient.radius.y, stops.data(), (int) stops.size());
        render_pop_clip(c);
    }

    void draw_conic_gradient(uint_ptr hdc, const background_layer &layer,
                             const background_layer::conic_gradient &gradient) override
    {
        render_ctx_t *c = (render_ctx_t *) hdc;
        if(!c || gradient.color_points.empty()) return;

        std::vector<render_gradient_stop> stops;
        build_stops(gradient.color_points, stops);

        int x = (int) layer.border_box.x;
        int y = (int) layer.border_box.y - scroll_y;
        int w = (int) layer.border_box.width;
        int h = (int) layer.border_box.height;
        if(w <= 0 || h <= 0) return;

        render_corner cs[4];
        layer_corners(layer, cs);

        render_push_clip(c, (int) layer.clip_box.x, (int) layer.clip_box.y - scroll_y, (int) layer.clip_box.width,
                         (int) layer.clip_box.height);
        render_fill_conic_gradient(c, x, y, w, h, cs, gradient.position.x, gradient.position.y - scroll_y, gradient.angle,
                                   gradient.radius, stops.data(), (int) stops.size());
        render_pop_clip(c);
    }

    void draw_list_marker(uint_ptr hdc, const list_marker &marker) override
    {
        render_ctx_t *c = (render_ctx_t *) hdc;
        if(!c) return;

        int x = (int) marker.pos.x;
        int y = (int) marker.pos.y - scroll_y;
        int w = (int) marker.pos.width;
        int h = (int) marker.pos.height;
        uint32_t color = cvt_color(marker.color);

        switch(marker.marker_type)
        {
        case list_style_type_disc:
            render_fill_circle(c, x + w / 2, y + h / 2, (w < h ? w : h) / 2, color);
            break;
        case list_style_type_circle:
            render_fill_circle(c, x + w / 2, y + h / 2, (w < h ? w : h) / 2, color);
            break;
        case list_style_type_square:
            render_fill_rect(c, x, y, w, h, color);
            break;
        default:
            break;
        }
    }

    /* ---------------- 图片 ---------------- */

    // Phase 17 Thirty One: data:image/...; base64,... inline pictures.
    // Decoding only, without formal extrapolation; decoded bytes to render_image_load_memory.
    // 阶段17 第三十一片：data:image/...;base64,... 的内联图片。
    // 只做解码，不做格式推断；解出来的字节交给 render_image_load_memory。
    static int b64_value(char c)
    {
        if(c >= 'A' && c <= 'Z') return c - 'A';
        if(c >= 'a' && c <= 'z') return c - 'a' + 26;
        if(c >= '0' && c <= '9') return c - '0' + 52;
        if(c == '+') return 62;
        if(c == '/') return 63;
        return -1;
    }

    static bool decode_data_url(const std::string &url, std::vector<unsigned char> &out, std::string &hint)
    {
        if(url.rfind("data:", 0) != 0) return false;
        size_t comma = url.find(',');
        if(comma == std::string::npos) return false;
        std::string header = url.substr(5, comma - 5);
        bool        base64 = header.find(";base64") != std::string::npos;
        size_t      semi   = header.find(';');
        hint = semi == std::string::npos ? header : header.substr(0, semi);
        std::string payload = url.substr(comma + 1);
        out.clear();
        if(base64)
        {
            uint32_t acc  = 0;
            int      bits = 0;
            for(char ch : payload)
            {
                if(std::isspace((unsigned char) ch)) continue;
                int v = b64_value(ch);
                if(v < 0) continue;
                acc = (acc << 6) | (uint32_t) v;
                bits += 6;
                while(bits >= 8)
                {
                    bits -= 8;
                    out.push_back((unsigned char) ((acc >> bits) & 0xFF));
                }
            }
            return !out.empty();
        }
        for(size_t i = 0; i < payload.size(); i++)
        {
            if(payload[i] == '%' && i + 2 < payload.size())
            {
                auto hex = [](char c) -> int {
                    if(c >= '0' && c <= '9') return c - '0';
                    if(c >= 'a' && c <= 'f') return c - 'a' + 10;
                    if(c >= 'A' && c <= 'F') return c - 'A' + 10;
                    return -1;
                };
                int hi = hex(payload[i + 1]), lo = hex(payload[i + 2]);
                if(hi >= 0 && lo >= 0)
                {
                    out.push_back((unsigned char) ((hi << 4) | lo));
                    i += 2;
                    continue;
                }
            }
            out.push_back((unsigned char) payload[i]);
        }
        return !out.empty();
    }

    static render_image_t *image_from_url(const std::string &url)
    {
        if(url.rfind("data:", 0) == 0)
        {
            std::vector<unsigned char> bytes;
            std::string                hint;
            if(!decode_data_url(url, bytes, hint)) return nullptr;
            return render_image_load_memory(bytes.data(), (int) bytes.size(), hint.c_str());
        }
        if(url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0)
        {
            // Stage 17, 32: Remote pictures walk WinHTTP bytes, then go memory decoded.
            // A single five-second timeout; failure returns the Nullptr without affecting the entire layout.
            // 阶段17 第三十二片：远程图片走 WinHTTP 取字节，再走内存解码。
            // 单张 5 秒超时；失败就返回 nullptr，不影响整页布局。
            char *body = nullptr;
            char *headers = nullptr;
            int   len = 0, status = 0;
            char  err[256] = {0};
            int rc = mini_ele_http_request(url.c_str(), "GET", nullptr, nullptr, 0, 5000,
                                           &body, &len, &status, &headers, nullptr, err, (int) sizeof(err));
            render_image_t *img = nullptr;
            if(rc == 0 && status >= 200 && status < 300 && body && len > 0)
            {
                img = render_image_load_memory((const unsigned char *) body, len, url.c_str());
            }
            if(body) mini_ele_bytes_free(body);
            if(headers) mini_ele_bytes_free(headers);
            return img;
        }
        return render_image_load(url.c_str());
    }

    // Stage 17 40: Check original dimensions for JS naturWidth/naturalHeight.
    // Local files and data URI can be decoded on site; http(s) only check already loaded caches to avoid
    // Synchronizes such networks as in attribute reading.
    // 阶段17 第四十片：给 JS 的 naturalWidth/naturalHeight 查原始尺寸。
    // 本地文件和 data URI 可以当场解码；http(s) 只查已经加载过的缓存，避免
    // 在属性读取里同步等网络。
    int intrinsic_size(const char *src, int *out_w, int *out_h)
    {
        if(!src || !src[0]) return 0;
        std::string url = resolve_url(src, nullptr);
        auto        it  = images.find(url);
        render_image_t *img = it == images.end() ? nullptr : it->second;
        if(!img)
        {
            if(url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0) return 0;
            img = image_from_url(url);
            if(!img) return 0;
            images[url] = img;
        }
        if(out_w) *out_w = render_image_width(img);
        if(out_h) *out_h = render_image_height(img);
        return 1;
    }

    // Phase 64: WebGL of the texture source pixels. And intrinsic_size share an decoded cache,
    // The returned pointer belongs to the cache. http(s) takes synchronised loads without cache and does not pursue the browser's symmetry/ CORS.
    // 阶段64：给 WebGL 的 HTMLImageElement 纹理源借像素。和 intrinsic_size 共用一份解码缓存，
    // 返回的指针归缓存所有。http(s) 未缓存时走同步加载，不追求浏览器的异步/CORS 语义。
    int image_pixels(const char *src, int *out_w, int *out_h, const unsigned char **out_rgba)
    {
        if(out_w) *out_w = 0;
        if(out_h) *out_h = 0;
        if(out_rgba) *out_rgba = nullptr;
        if(!src || !src[0]) return 0;
        std::string url = resolve_url(src, nullptr);
        auto        it  = images.find(url);
        render_image_t *img = it == images.end() ? nullptr : it->second;
        if(!img)
        {
            img = image_from_url(url);
            if(!img) return 0;
            images[url] = img;
        }
        if(out_w) *out_w = render_image_width(img);
        if(out_h) *out_h = render_image_height(img);
        if(out_rgba) *out_rgba = render_image_rgba(img);
        return *out_rgba ? 1 : 0;
    }

    void load_image(const char *src, const char *baseurl, bool) override
    {
        std::string url = resolve_url(src, baseurl);
        if(url.empty() || images.count(url)) return;
        render_image_t *img = image_from_url(url);
        images[url]         = img ? img : nullptr;
        if(!img)
        {
            std::fprintf(stderr, "[page] 图片加载失败：%s\n", url.c_str());
        }
    }

    void get_image_size(const char *src, const char *baseurl, size &sz) override
    {
        std::string     url = resolve_url(src, baseurl);
        render_image_t *img = nullptr;
        auto            it  = images.find(url);
        if(it != images.end())
        {
            img = it->second;
        } else
        {
            img = image_from_url(url);
            images[url] = img;
        }
        if(img)
        {
            sz = size((pixel_t) render_image_width(img), (pixel_t) render_image_height(img));
        } else
        {
            sz = size((pixel_t) 0, (pixel_t) 0);
        }
    }

    void draw_image(uint_ptr hdc, const background_layer &layer, const std::string &url,
                    const std::string &baseurl) override
    {
        render_ctx_t *c = (render_ctx_t *) hdc;
        if(!c) return;

        // Listhtml separates src from baseurl; images tables are stored by a complete path after resolve_url,
        // We have to spell it with the same calibre once, or we'll never find a loaded image.
        // litehtml 把 src 和 baseurl 分开传；images 表是按 resolve_url 后的完整路径存的，
        // 这里必须用同一口径拼一次，否则 `<img>` 永远查不到已经加载好的图像。
        std::string key = resolve_url(url.c_str(), baseurl.c_str());
        auto        it  = images.find(key);
        if(it == images.end() || !it->second) return;

        int x = (int) layer.origin_box.x;
        int y = (int) layer.origin_box.y - scroll_y;
        int w = (int) layer.origin_box.width;
        int h = (int) layer.origin_box.height;
        if(w <= 0 || h <= 0) return;

        int dw = w, dh = h, dx = x, dy = y;
        std::string fit = layer.object_fit;
        for(char &ch : fit) ch = (char) std::tolower((unsigned char) ch);
        int iw = render_image_width(it->second);
        int ih = render_image_height(it->second);
        if(iw > 0 && ih > 0 && (fit == "cover" || fit == "contain" || fit == "none" || fit == "scale-down"))
        {
            float box_ratio = (float) w / (float) h;
            float img_ratio = (float) iw / (float) ih;
            if(fit == "none")
            {
                dw = iw;
                dh = ih;
            } else if(fit == "contain" || (fit == "scale-down" && (iw > w || ih > h)))
            {
                if(img_ratio > box_ratio) { dw = w; dh = (int) ((float) w / img_ratio); }
                else                       { dh = h; dw = (int) ((float) h * img_ratio); }
            } else if(fit == "scale-down")
            {
                dw = iw;
                dh = ih;
            } else
            {
                if(img_ratio > box_ratio) { dh = h; dw = (int) ((float) h * img_ratio); }
                else                       { dw = w; dh = (int) ((float) w / img_ratio); }
            }
            dx = x + (w - dw) / 2;
            dy = y + (h - dh) / 2;

            std::string op = layer.object_position;
            for(char &ch : op) ch = (char) std::tolower((unsigned char) ch);
            std::vector<std::string> pt;
            std::string              pw;
            for(char ch : op)
            {
                if(std::isspace((unsigned char) ch))
                {
                    if(!pw.empty()) { pt.push_back(pw); pw.clear(); }
                } else
                {
                    pw += ch;
                }
            }
            if(!pw.empty()) pt.push_back(pw);

            auto place = [](const std::string &tok, int free, float &out) -> bool {
                if(tok == "left" || tok == "top") { out = 0.0f; return true; }
                if(tok == "right" || tok == "bottom") { out = (float) free; return true; }
                if(tok == "center") { out = (float) free / 2.0f; return true; }
                if(!tok.empty() && tok.back() == '%')
                {
                    out = (float) free * (float) std::atof(tok.substr(0, tok.size() - 1).c_str()) / 100.0f;
                    return true;
                }
                if(tok.size() > 2 && tok.substr(tok.size() - 2) == "px")
                {
                    out = (float) std::atof(tok.substr(0, tok.size() - 2).c_str());
                    return true;
                }
                return false;
            };

            float px = (float) (w - dw) / 2.0f;
            float py = (float) (h - dh) / 2.0f;
            auto  is_x_kw = [](const std::string &s) { return s == "left" || s == "right"; };
            auto  is_y_kw = [](const std::string &s) { return s == "top" || s == "bottom"; };
            if(pt.size() >= 2)
            {
                std::string a = pt[0], b = pt[1];
                if(is_y_kw(a) && is_x_kw(b)) std::swap(a, b);
                if(place(a, w - dw, px) && place(b, h - dh, py))
                {
                    dx = x + (int) px;
                    dy = y + (int) py;
                }
            } else if(pt.size() == 1)
            {
                if(is_y_kw(pt[0]))
                {
                    if(place(pt[0], h - dh, py)) dy = y + (int) py;
                } else if(place(pt[0], w - dw, px))
                {
                    dx = x + (int) px;
                }
            }
        }

        render_push_clip(c, (int) layer.clip_box.x, (int) layer.clip_box.y - scroll_y, (int) layer.clip_box.width,
                         (int) layer.clip_box.height);
        render_corner cs[4];
        layer_corners(layer, cs);
        if(std::getenv("WEBGLANCE_TRACE_IMAGE"))
            std::fprintf(stderr,
                         "[img] url=%s origin=(%d,%d %dx%d) border=(%d,%d %dx%d) r=(%.1f,%.1f)/(%.1f,%.1f)\n",
                         key.c_str(), (int) layer.origin_box.x, (int) layer.origin_box.y - scroll_y,
                         (int) layer.origin_box.width, (int) layer.origin_box.height, (int) layer.border_box.x,
                         (int) layer.border_box.y - scroll_y, (int) layer.border_box.width,
                         (int) layer.border_box.height, cs[0].rx, cs[0].ry, cs[1].rx, cs[1].ry);
        bool rounded = false;
        for(int i = 0; i < 4; i++)
            if(cs[i].rx > 0.0f || cs[i].ry > 0.0f) rounded = true;
        if(rounded)
            render_draw_image_rounded(c, it->second, dx, dy, dw, dh, layer.opacity,
                                      (int) layer.border_box.x, (int) layer.border_box.y - scroll_y,
                                      (int) layer.border_box.width, (int) layer.border_box.height, cs);
        else
            render_draw_image(c, it->second, dx, dy, dw, dh, layer.opacity);
        render_pop_clip(c);
    }

    /* ---------------- 裁剪 ---------------- */

    void set_clip(const position &pos, const border_radiuses &radius) override
    {
        if(!ctx) return;
        render_corner cs[4];
        cs[0].rx = (float) radius.top_left_x;
        cs[0].ry = (float) radius.top_left_y;
        cs[1].rx = (float) radius.top_right_x;
        cs[1].ry = (float) radius.top_right_y;
        cs[2].rx = (float) radius.bottom_right_x;
        cs[2].ry = (float) radius.bottom_right_y;
        cs[3].rx = (float) radius.bottom_left_x;
        cs[3].ry = (float) radius.bottom_left_y;
        render_push_clip_rounded(ctx, (int) pos.x, (int) pos.y - scroll_y, (int) pos.width,
                                 (int) pos.height, cs);
    }

    void del_clip() override
    {
        if(!ctx) return;
        render_pop_clip(ctx);
    }

    /* ---------------- 环境 ---------------- */

    pixel_t pt_to_px(float pt) const override
    {
        return pt * 96.0f / 72.0f;
    }

    pixel_t get_default_font_size() const override
    {
        return (pixel_t) default_font_size;
    }

    const char *get_default_font_name() const override
    {
        return font_family.c_str();
    }

    void get_viewport(position &viewport) const override
    {
        viewport = position((pixel_t) 0, (pixel_t) 0, (pixel_t) viewport_w, (pixel_t) viewport_h);
    }

    void get_media_features(media_features &media) const override
    {
        position client;
        get_viewport(client);
        media.type        = media_type_screen;
        media.width       = client.width;
        media.height      = client.height;
        media.device_width  = client.width;
        media.device_height = client.height;
        media.color       = 8;
        media.monochrome  = 0;
        media.color_index = 0;
        media.resolution  = 96;
    }

    void get_language(std::string &language, std::string &culture) const override
    {
        language = "zh-CN";
        culture  = "zh-CN";
    }

    void set_caption(const char *) override
    {
    }

    void set_base_url(const char *base_url) override
    {
        if(base_url && base_url[0])
        {
            std::string b(base_url);
            size_t      slash = b.find_last_of("/\\");
            if(slash != std::string::npos) base_dir = b.substr(0, slash);
        }
    }

    void link(const std::shared_ptr<document> &, const element::ptr &) override
    {
    }

    void on_anchor_click(const char *url, const element::ptr &el) override
    {
        if(!js || !url || !url[0]) return;
        // Phase 36: `target=_blank` Open new labels in the same process; label their own document history
        // Take over by the main cycle tab_slot. Could not close temporary folder: %s
        // Current tab processing, do not pretend to have WindowProxy.
        // 阶段36：`target=_blank` 开同一个进程里的新标签；标签自己的文档历史
        // 由主循环的 tab_slot 接管。其它 target（_self/_top/命名窗口）仍按
        // 当前标签处理，不假装有 WindowProxy。
        const char *target = el ? el->get_attr("target") : nullptr;
        if(target && target[0] && _stricmp(target, "_blank") == 0 &&
           mini_ele::js_engine_request_new_tab(js, url))
            return;
        // Stage 34: Hand over the localization syntax to JS. Walk with document (#session); cross-document by
        // Js_host.request_navigation Remember, the main cycle is next frame reconstruction page.
        // 阶段34：交给 JS 的 location 语义。同文档（#片段）走真栈；跨文档由
        // js_host.request_navigation 记一笔，主循环下一帧重建页面。
        mini_ele::js_engine_request_navigation(js, url, 0);
    }

    void on_mouse_event(const element::ptr &, mouse_event event) override
    {
        // Stage 4: Mouse enters and leaves elements. litehtml to enter/leave, side motionover/mouseout
        // By page_mouse_move unified distribution (where coordinates can be obtained and only one target is processed for one move at a time).
        // 阶段4：鼠标进出元素。litehtml 只给 enter/leave，JS 侧的 mouseover/mouseout
        // 由 page_mouse_move 统一派发（那里能拿到坐标，且一次移动只处理一个目标）。
        if(std::getenv("WEBGLANCE_TRACE_EVENT"))
        {
            std::fprintf(stderr, "[event] %s\n", event == mouse_event_enter ? "enter" : "leave");
        }
    }

    void set_cursor(const char *cursor_name) override
    {
        cursor = cursor_name ? cursor_name : "";
    }

    void transform_text(std::string &, text_transform) override
    {
        // Phase 4 and then text-transform
        // 阶段4 再做 text-transform
    }

    // Phase 47: <link rel=stylesheet integrity="..."> Summary. It's a litehtml.
    // Import_css Only for URL, not for element properties; here you press the parsed Lexbor tree backcheck.
    // When the same URL multiple link, either band returns it.
    // 阶段47：<link rel=stylesheet integrity="..."> 的摘要。litehtml 的
    // import_css 只给 URL，不给元素属性；这里按解析后的 Lexbor 树反查。
    // 同一 URL 有多条 link 时，任一条带 integrity 就返回它。
    std::string link_integrity_for(const std::string &resolved, const std::string &baseurl) const
    {
        if(!lex_doc || resolved.empty()) return std::string();
        struct walker
        {
            const olive_container *self;
            const std::string &resolved;
            const std::string &baseurl;
            std::string found;

            void visit(lxb_dom_node_t *n)
            {
                if(!n || !found.empty()) return;
                if(n->type == LXB_DOM_NODE_TYPE_ELEMENT)
                {
                    lxb_dom_element_t *el = lxb_dom_interface_element(n);
                    size_t             nl = 0;
                    const unsigned char *tag = lxb_dom_element_local_name(el, &nl);
                    if(tag && nl == 4 && std::strncmp((const char *) tag, "link", 4) == 0)
                    {
                        size_t rel_len = 0, href_len = 0, sri_len = 0;
                        const unsigned char *rel = lxb_dom_element_get_attribute(
                            el, (const unsigned char *) "rel", 3, &rel_len);
                        const unsigned char *href = lxb_dom_element_get_attribute(
                            el, (const unsigned char *) "href", 4, &href_len);
                        const unsigned char *sri = lxb_dom_element_get_attribute(
                            el, (const unsigned char *) "integrity", 9, &sri_len);
                        if(rel && href && sri && sri[0])
                        {
                            std::string rel_text((const char *) rel);
                            if(rel_text.find("stylesheet") != std::string::npos)
                            {
                                std::string abs = self->resolve_url((const char *) href, baseurl.c_str());
                                if(abs == resolved)
                                {
                                    found.assign((const char *) sri);
                                    return;
                                }
                            }
                        }
                    }
                }
                for(lxb_dom_node_t *c = n->first_child; c; c = c->next) visit(c);
            }
        } w{this, resolved, baseurl, std::string()};
        w.visit(mini_ele::lexbor_document_node(lex_doc));
        return w.found;
    }

    void import_css(std::string &text, const std::string &url, std::string &baseurl) override
    {
        std::string path = resolve_url(url.c_str(), baseurl.c_str());
        if(!path.empty() && (path.compare(0, 7, "http://") == 0 || path.compare(0, 8, "https://") == 0))
        {
            // Stage 37: <link rel=stylesheet> and CSS @import network branches.
            // Only 2xx; empty text to deny the HTML contaminated style of 404 when style sheets fail.
            // 阶段37：<link rel=stylesheet> 与 CSS @import 的网络分支。
            // 只接 2xx；样式表失败时清空 text，不让 404 的 HTML 污染样式。
            char *body    = nullptr;
            int   len     = 0;
            int   status  = 0;
            char *headers = nullptr;
            char  err[256] = {0};
            // Stage 47: Stylesheet is a sub-resource request, SameSite context document URL.
            // 阶段47：样式表是子资源请求，SameSite 上下文用文档 URL。
            mini_ele_cookie_set_context(baseurl.c_str(), "GET", 0);
            int rc = mini_ele_http_request(path.c_str(), "GET", nullptr, nullptr, 0, 15000, &body, &len,
                                           &status, &headers, nullptr, err, (int) sizeof err);
            if(headers) mini_ele_bytes_free(headers);
            if(rc == 0 && status >= 200 && status < 300 && body && len > 0)
            {
                std::string integrity = link_integrity_for(path, baseurl);
                if(!integrity.empty())
                {
                    char sri_err[256] = {0};
                    if(!mini_ele_sri_verify(body, len, integrity.c_str(), sri_err, (int) sizeof sri_err))
                    {
                        std::fprintf(stderr, "[sri] 外链样式表被拒绝：%s（%s）\n", path.c_str(),
                                     sri_err[0] ? sri_err : "SRI 校验失败");
                        text.clear();
                        if(body) mini_ele_bytes_free(body);
                        return;
                    }
                }
                text.assign(body, (size_t) len);
                baseurl = path;
                resolve_css_vars(text, css_vars);
                font_face_scan_css_with_base(text.c_str(), text.size(), path.c_str());
            }
            else
            {
                std::fprintf(stderr, "[page] 网络 @import 失败：%s（%s，HTTP %d）\n", path.c_str(),
                             err[0] ? err : "未知原因", status);
                text.clear();
            }
            if(body) mini_ele_bytes_free(body);
        }
        else if(!path.empty() && file_exists(path))
        {
            std::string css = read_text_file(path);
            std::string integrity = link_integrity_for(path, baseurl);
            if(!integrity.empty())
            {
                char sri_err[256] = {0};
                if(!mini_ele_sri_verify(css.data(), (int) css.size(), integrity.c_str(), sri_err,
                                        (int) sizeof sri_err))
                {
                    std::fprintf(stderr, "[sri] 外链样式表被拒绝：%s（%s）\n", path.c_str(),
                                 sri_err[0] ? sri_err : "SRI 校验失败");
                    text.clear();
                    return;
                }
            }
            baseurl = path;
            text    = css;
            // Stylesheets are opened as soon as they come in var() : litehtml does not recognize variables and declares the whole article invalid one step later.
            // 样式表一进来就展开 var()：litehtml 不认变量，晚一步就整条声明失效。
            resolve_css_vars(text, css_vars);
            font_face_scan_css_with_base(text.c_str(), text.size(), path.c_str());
        } else
        {
            std::fprintf(stderr, "[page] @import 失败：%s\n", path.c_str());
            text.clear();
        }
    }

    element::ptr create_element(const char *tag_name, const string_map &, const std::shared_ptr<document> &doc) override
    {
        // Stage 49: frame hand over to custom replacement elements; the rest of the labels still returns nullaptr,
        // Let the litehtml take its own el_para / el_image / el_style specialty class.
        // 阶段49：iframe 交给自定义替换元素；其余标签仍返回 nullptr，
        // 让 litehtml 走它自己的 el_para / el_image / el_style 等特化类。
        if(tag_name && std::strcmp(tag_name, "iframe") == 0)
            return std::make_shared<el_iframe>(doc);
        return nullptr;
    }
};

} /* namespace */

struct page;
// Stage 50: frame Sandbox bit. All defaults (sandbox properties without any allow-*);
// These bits are not part of the judgement when no Sandbox attribute is written.
// 阶段50：iframe sandbox 位。缺省（有 sandbox 属性但不带任何 allow-*）全部关闭；
// 没写 sandbox 属性时这些位不参与判断。
enum
{
    kSandboxScripts    = 1u << 0,
    kSandboxSameOrigin = 1u << 1,
    kSandboxForms      = 1u << 2,
    kSandboxTopNav     = 1u << 3,
    kSandboxPopups     = 1u << 4,
    kSandboxModals     = 1u << 5,
    kSandboxPointer    = 1u << 6,
};

// Phase 49: A host record of a frame. Itehtml only gives the rectangle, here holds the subpage with message identity.
// 阶段49：一个 iframe 的宿主记录。litehtml 只给矩形，这里持有子 page 与消息身份。
struct embedded_frame
{
    lxb_dom_node_t *node = nullptr;
    // Child Page By Father
    // 子 page 由父 page own
    page           *child = nullptr;
    std::string     id;
    // Parsed absolute URL; dynamic src
    // 已解析的绝对 URL；动态 src 用它比对
    std::string     src;
    // Original value of srcdoc; dynamically modified it also reload
    // srcdoc 原值；动态改它也要重载
    std::string     srcdoc;
    bool            srcdoc_present = false;
    std::string     origin;
    // Phase 50: allow-* bits; 0 and present=1 for total ban
    // 阶段50：allow-* 位；0 且 present=1 表示全禁
    unsigned        sandbox_flags = 0;
    int             sandbox_present = 0;
    // Sandbox does not allow-same-origin:origin press"nul"
    // sandbox 未 allow-same-origin：origin 按 "null"
    int             opaque_origin   = 0;
    int             failed = 0;
};

// Stage 49: Cross message queue. source_id is empty = from the parent window;
// Non-empty = recreated from a child ' s rame (on the parent page when received)
// 阶段49：跨 iframe 的消息队列。source_id 为空 = 来自父窗口；
// 非空 = 来自某个子 frame（父页收到时用它重建 MessageEvent.source）。
struct frame_message
{
    std::string json;
    std::string origin;
    std::string source_id;
};

// Phase 8: Layout snapshot entry for one element (document coordinates + content fingerprints, see lexbor_node_signature)
// 阶段8：一个元素的布局快照条目（文档坐标 + 内容指纹，见 lexbor_node_signature）
struct page_snap
{
    lxb_dom_node_t *node = nullptr;
    int             x = 0, y = 0, w = 0, h = 0;
    // Subtree actual drawing range (spread-out font) for"How much old is to erase"
    // 子树实际绘制范围（含溢出的字形），用于"旧内容要擦掉多少"
    int             sx0 = 0, sy0 = 0, sx1 = 0, sy1 = 0;
    uint32_t        sig = 0;
};

// Phase 10: Scroll position of a container (to move back by node before reconstruction, after reconstruction, see scroll_state_save)
// 阶段10：一个容器的滚动位置（重建前拍、重建后按节点搬回去，见 scroll_state_save）
struct page_scroll_state
{
    lxb_dom_node_t *node = nullptr;
    int             top = 0;
    int             left = 0;
};

struct page {
    document::ptr   doc;    olive_container *cont = nullptr;
    std::string      internal_head_styles;
    int              width = 0;
    int              height = 0;
    // Stage 3: Variable DOM held by Lexbor. After it's finished, we'll rebuild the doc.
    // Rebuild_render_tree It's private, it can only be rebuilt. No script here is the results of the raw resolution.
    // 阶段3：可变 DOM 归 Lexbor 持有。JS 改完它，就按它重建 doc（litehtml 的
    // rebuild_render_tree 是私有的，只能整棵重建）。没有脚本时这里是 raw 解析结果。
    uint32_t         background = 0xFFFFFFFFu;
    lxb_html_document_t *lex = nullptr;
    // Stage 4: JS Run with page-based (add EventListener echo to end)
    // 阶段4：JS 运行时随页面常驻（addEventListener 的回调要活到页面结束）
    mini_ele::js_engine *js = nullptr;
    // Stage 7: Scroll position hooks to JS (JS Layers recognize only these three functional pointers, do not know litehtml)
    // 阶段7：交给 JS 的滚动位置钩子（JS 层只认这三个函数指针，不认识 litehtml）
    mini_ele::js_host    js_host{};
    // Litehtml Element →Lexbor Node; refilling each re-entry file, hit test is rechecked by it
    // litehtml 元素 → Lexbor 节点；每次重建文档时重填，命中测试靠它反查
    mini_ele::element_node_map map;
    int             scroll_y  = 0;
    // Lbutton_down time target for determination
    // lbutton_down 时的目标，用于判定 click
    lxb_dom_node_t *down_node = nullptr;
    // Current Suspended Target for Mouseover/mouseout
    // 当前悬停目标，用于 mouseover/mouseout
    lxb_dom_node_t *over_node = nullptr;
    // Phase 12: Keyboard event acceptance target (focus element). Next focus chain and <input> edit fill here;
    // Inputs to document root-document listening devices for space-time keyboard events must have been received, elements by bubbles.
    // 阶段12：键盘事件的接收目标（焦点元素）。下一片接焦点链与 <input> 编辑时填这里；
    // 为空时键盘事件投给 document 根——document 监听器一定收到，元素靠冒泡收到。
    lxb_dom_node_t *focus_node = nullptr;
    // The contract (R18): Lexbor resolves failure back to gumbo, the path is not variable DOM, scripts and events are not available.
    // This downgrading cannot be left on the console alone -- at the top of the picture, draw a hint, or be miscalculated as"showable, no move"bug.
    // 契约（R18）：Lexbor 解析失败会回退 gumbo，那条路径没有可变 DOM、脚本与事件都不可用。
    // 这种降级不能只留在控制台——画面顶部要画提示条，否则容易被误判成"能显示、点不动"的 bug。
    int             degraded  = 0;
    // Stage 4.5 Dirty rectangle (** point of view**, not document coordinates):
    // Dirty = 0 indicates that the contents of the buffer zone remain valid; dirty_full = 1 indicates that the entire screen is to be redrawn.
    // The mouse entry is converted from the redraw_box (document coordinates) of litehtml, rolling/resize/rebuilds the whole screen.
    // Phase 15, two: from"all changes and one UNion"to ** maximum 8 rectangles**-
    // When the two parts of the container are changed once each, the old writing takes the large piece of the middle and redraws it.
    // 阶段4.5 脏矩形（**视口坐标**，不是文档坐标）：
    // dirty = 0 表示缓冲区内容仍然有效；dirty_full = 1 表示整屏要重画。
    // 鼠标入口从 litehtml 的 redraw_box（文档坐标）换算过来，滚动/resize/重建一律整屏。
    // 阶段15 第二片：从"所有变化并成一个 union"改成**最多 8 个矩形**——
    // 容器里左右两块各变一次时，老写法会把中间那一大片也并进去重画。
    struct dirty_rect
    {
        int x0, y0, x1, y1;
    };
    int             dirty      = 1;
    int             dirty_full = 1;
    dirty_rect      dirty_rects[8];
    int             dirty_rect_count = 0;
    // Stage 15, second set of blit-scroll books:
    // The buffer size used for the last rendering + the one in scroll_y. The premise for moving pixels is"the same buffer, the same window."
    // None of the items that are not in line with this is moved (more difficult to trace than wrong).
    // Top_inset By main (when Clay top bars = bar_height) without touching these lines.
    // 阶段15 第二片 blit-scroll 的账本：
    // 上次渲染用的缓冲尺寸 + 那次的 scroll_y。搬像素的前提是"同一块缓冲、同一个视口"，
    // 任何一项与本次不符就不要搬（搬错比不搬难查得多）。
    // top_inset 由 main 告知（有 Clay 顶栏时 = bar_height），搬的时候不碰这些行。
    int             top_inset        = 0;
    // I haven't done it yet.
    // -1 = 还没画过，没账可对
    int             last_scroll_y    = -1;
    int             last_w = 0, last_h = 0;
    // Number of moves (self-checks/ logs)
    // 搬过多少次（自检/日志用）
    int             blit_count       = 0;
    // 1 = this dirty area is created by a"scrolling of the entire page"
    // 1 = 本次脏区纯粹由"整页滚动"产生，可搬
    int             dirty_scroll     = 0;
    // Reason for full-screen repainting, only for logs (R16)
    // 整屏重绘的原因，只用于日志（R16）
    const char     *dirty_why = NULL;
    // Stage 6: Document title (window title). Stage 15 is no longer only for that moment:
    // `JS 改 document.title` → js_host.set_title → 这里更新；主循环每帧比对，变了就 SDL_SetWindowTitle。
    // 阶段6：文档标题（窗口标题用）。阶段15 起不再只认载入那一刻：
    // `JS 改 document.title` → js_host.set_title → 这里更新；主循环每帧比对，变了就 SDL_SetWindowTitle。
    char            title[256] = {0};
    // Stage 7: Scroll event depth. JS Block the first layer of the scrolltop in the rollback.
    // In case two processing functions trigger each other until they explode.
    // 阶段7：scroll 事件的派发深度。JS 在 scroll 回调里再改 scrollTop 时先挡一层，
    // 免得两个处理函数互相触发直到爆栈
    int             scroll_depth = 0;
    // Stage 7: Last mouse position (view mouth coordinates). DOM Rebuilding will clear the litehtml's suspension,
    // And if there's a timer/r AF on the page changing DOM, rebuilding is normal -- - We have to use this position when we rebuild.
    // Suspend recalculation once, otherwise the pointer will not move: hover will always be dead (windows are measured)
    // 阶段7：最后一次鼠标位置（视口坐标）。DOM 重建会把 litehtml 的悬停状态清空，
    // 而页面里只要有定时器/rAF 在改 DOM，重建就是常态——重建后必须用这个位置把
    // 悬停重新判定一次，否则指针不动时 :hover 会一直是死的（窗口态实测踩到）
    int             last_mx = 0, last_my = 0;
    int             has_mouse = 0;
    // Phase 8: Layout snapshot for local redrawing. The old (Lexbor node → document coordinate box) before each reconstruction +
    // Fingerprints) Rebuild render and take a new one, and the difference between the two sides is"the place that really changed."
    // 阶段8：局部重绘用的布局快照。每次重建前拍一次旧的（Lexbor 节点 → 文档坐标盒子 +
    // 指纹），重建 render 完再拍一次新的，两边的差就是"真正变了的地方"。
    std::vector<page_snap> snap;
    // Phase 8: Accumulation of the number of reconstructions, to be used only to compress the log harvest into"one line per 64 lines"(previously each line would be painted)
    // 阶段8：重建次数的累计，只用于把日志收敛成"每 64 次一行"（原来每次一行会刷屏）
    int             rebuild_count = 0;
    // Phase 8: Local redrawing, also for log collection only
    // 阶段8：局部重绘次数，同样只用于日志收敛
    int             repaint_count = 0;
    // Stage 9: Number of times overflow containers are eaten on the wheel, only for log collection
    // 阶段9：被 overflow 容器吃掉滚轮的次数，只用于日志收敛
    int             scroll_count = 0;
    // Phase 10: JS Write unmistakable tips for scrollTop (only on previous occasions, without screens)
    // 阶段10：JS 写 scrollTop 写不动的提示次数（只提示前几次，免得刷屏）
    int             elem_scroll_warn = 0;
    // Phase 10: Scroll position of the container before reconstruction (reconstructed and moved back as it is)
    // 阶段10：重建前的容器滚动位置（按 Lexbor 节点记，重建后原样搬回）
    std::vector<page_scroll_state> scroll_state;
    // Stage 12, three: The input box edits the position. The only real source of value is the text node in DOM,
    // Here's just a"copy when focus comes in + cursor subscript + there's no modified"to calculate change events and draw cursors.
    // 阶段12 第三片：输入框编辑态。value 的唯一真源是 DOM 里的那个文本节点，
    // 这里只是"焦点进来时的副本 + 光标下标 + 有没有被改过"，用于算 change 事件和画光标。
    lxb_dom_node_t *edit_node    = nullptr;
    // The value of the moment the focus comes in.
    // 焦点进来那一刻的值（判 change）
    std::string     edit_value;
    // *Byte subscript** (UTF -8): Insert/delete by code points, but drop points must be bytes
    // *字节下标**（UTF-8）：插入/删除按码点走，但落点必须是字节
    int             edit_caret   = 0;
    int             edit_changed = 0;
    // Phase 16 First: IME combination. preedit only for ** display** (drawing in cursor, underlined), not written DOM --
    // Write it in, you have to deal with"what to replace when you submit it"and make it read input. Candidate window by SDL /system.
    // 阶段16 第一片：IME 组合态。preedit 只用于**显示**（画在光标处、带下划线），不写进 DOM——
    // 写进去就得处理"提交时替换哪一段"，还会让 JS 在 input 里读到拼音。候选窗由 SDL/系统画。
    std::string     edit_preedit;
    // Constituent start (bytes), 1 = not given
    // 组合串里的选区起点（字节），-1 = 没给
    int             preedit_sel_start = -1;
    int             preedit_sel_len   = -1;
    // Stage 16 First: Printable ASCII (0 = none) just inserted by ** key**.
    // The same button SDL will be given both to Keydown and TEXT_INPUT, TEXT_INPUT heavy upon arrival.
    // 阶段16 第一片：刚由**按键**插进去的那个可打印 ASCII（0 = 没有）。
    // 同一次按键 SDL 会同时给 keydown 和 TEXT_INPUT，TEXT_INPUT 到达时靠它去重。
    int             edit_key_char     = 0;
    // Stage 16: Constituency. anchor ="the unmoved side"(subscript bytes), the active end is edit_caret.
    // -1 or the equivalent of edit_caret means that ** there are no constituencies** — so that"Shift turns back to where it came from"can naturally degrade into a cursor.
    // 阶段16 第二片：选区。锚点 = "不动的那一头"（字节下标），活动端就是 edit_caret。
    // -1 或与 edit_caret 相等都表示**没有选区**——这样"Shift 扩选后缩回原处"能自然退化成光标。
    int             edit_sel_anchor   = -1;
    // Phase 13 First: LocalStorage Crash File (% LOCALAPPDATA \webglance\storage\ <hash>.dat).
    // The page layer only does"whole reading and writing bytes"and the serialized format is attached to JS layers (js_dom.cpp status *).
    // 阶段13 第一片：localStorage 的落盘文件（%LOCALAPPDATA%\webglance\storage\<hash>.dat）。
    // 页面层只做"整份读写字节"，序列化格式归 JS 层（js_dom.cpp 的 storage_*）。
    std::string     storage_path;
    std::string     page_url;
    std::string     document_url;
    std::string     request_base;
    std::string     initial_hash;
    // Stage 34: JS Navigational intent. Remember only strings/marks, and rebuilds the page in the main cycle.
    // 阶段34：JS 发来的导航意图。只记字符串/标志，重建页面在主循环做。
    std::string     pending_nav;
    std::string     pending_nav_url;
    int             pending_nav_replace = 0;
    int             pending_reload      = 0;
    // Reload the current location.href, save qury#hash
    // 重载用当前 location.href，保住 ?query#hash
    std::string     pending_reload_url;
    // Stage 35: Cross-document back/intention (delta relative to current document)
    // 阶段35：跨文档后退/前进意图（delta 相对当前文档）
    int             pending_history     = 0;
    int             pending_history_delta = 0;
    int             doc_history_len     = 0;
    // Phase 36: `<a target="_blank">` New label intent (absolute file:/// URL)
    // 阶段36：`<a target="_blank">` 新标签意图（绝对 file:/// URL）
    int             pending_new_tab     = 0;
    std::string     pending_new_tab_url;
    // Stage 14: Canvas has pixel updates. And dichotomy: ditty is"DOM Changed to rebuild the whole tree,"
    // Canvas_pending Just to say"there's a canvas to be reposted"and reconstruction should not take place (see note canvas_changed).
    // The stickers follow the same path as the tile: take the dirty areas by the canvas box and redraw only the boxes in the next frame.
    // 阶段14：canvas 有像素更新。和 dirty 分开记：dirty 是"DOM 变了要整棵重建"，
    // canvas_pending 只表示"有画布要重贴一次"，重建反而不该发生（见 canvas_changed 的注释）。
    // 贴图走的是和 tile 一样的路径：按画布盒子取脏区，下一帧只重画那几个盒子。
    int             canvas_pending = 0;
    // Phase 24: Eruda DevTools. Injected = eruda.js has entered the entire page and entered over;
    // The visible is the status of the panel that we remember for ourselves (real value over eruda, but each switch was initiated by us.
    // Write a round-trip that saves"readback JS and judges"and avoids"JS the wrong state of the panel").
    // 阶段24：Eruda DevTools。injected = eruda.js 已经进了页面全局并 init 过；
    // visible 是我们自己记的面板显示状态（真值在 eruda 那边，但每次切换都是我们发起的，
    // 记一份能省掉"回读 JS 再判断"的往返，也避免"JS 还没建好面板"时状态错位）。
    int             devtools_injected = 0;
    int             devtools_visible  = 0;
    // Phase 49: frame tree. Father Page Holds Son Page; Son Page Only parent_page nudity pointer
    // (The order of destruction is fixed as"first son after father", see page_destroy).
    // 阶段49：iframe 树。父 page 持有子 page；子 page 只持 parent_page 裸指针
    // （销毁顺序固定为"先子后父"，见 page_destroy）。
    page *parent_page = nullptr;
    int   frame_depth = 0;
    // Page in parent page
    // 本页在父页里的 frame id；顶层为空
    std::string frame_id;
    // Document origin (http(s) with scheme://host:port, file:///)
    // 文档 origin（http(s) 用 scheme://host:port，file 用 file://）
    std::string origin;
    std::vector<std::unique_ptr<embedded_frame>> frames;
    // Iframe currently under the pointer
    // 当前指针下的 iframe
    embedded_frame *hover_frame = nullptr;
    // Current keyboard/input/Caret belong iframe
    // 当前键盘/输入/Caret 归属的 iframe
    embedded_frame *active_frame = nullptr;
    // Press which frame happened.
    // 按下发生在哪个 iframe（抬起/点击按它闭环）
    embedded_frame *down_frame = nullptr;
    // Stage 50: Scrollbars to which frame to drag
    // 阶段50：正在拖哪个子帧的滚动条
    embedded_frame *scroll_frame = nullptr;
    // Grab offset in thumb while dragging the scrollbar
    // 拖滚动条时，拇指内的抓取偏移
    int             scroll_grab  = 0;
    // Postmessage to be sent
    // 待派发的 postMessage
    std::vector<frame_message> inbox;
    // Stage 50: This page is in the status of Sandbox when it was used as a frame. Only the actions that this page can initiate
    // (popups/modals / top penetration), rendering and input are not affected.
    // 阶段50：本页自身作为 iframe 时的 sandbox 状态。只影响本页能发起的动作
    // （popups / modals / top navigation），渲染与输入不受影响。
    int             sandbox_present = 0;
    unsigned        sandbox_flags   = 0;
    int             opaque_origin   = 0;
};

// Phase 17 Film 40: Current Activity Page. The Img naturalWidth attribute is to be in the page container
// Picture cache, but JS layers cannot be reached page_t; one pointer under a single page shell is sufficient.
// 阶段17 第四十片：当前活动页。js_dom 的 img naturalWidth 属性要用页面容器里的
// 图片缓存，但 JS 层拿不到 page_t；单页面外壳下用一个指针足够。
static struct page *g_active_page = nullptr;

// Phase 49: page_create internal version. Leavent/ frame_id Page
// "I'm in which frame,"window.parent / postmessage is the point.
// 阶段49：page_create 的内部版本。parent/frame_id 让子 page 在跑脚本前就拿到
// "我在哪个 iframe 里"，window.parent / postMessage 才有落脚点。
extern "C" {
static page *page_create_internal(const char *html, int width, int height, const page_options *opts,
                                  page *parent, const char *frame_id, int frame_depth);
static void page_destroy_internal(page *p);
}

/* ------------------------------ 阶段49：iframe 基础工具 ------------------------------ */

static std::string frame_attr(lxb_dom_node_t *node, const char *name)
{
    if(!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT) return std::string();
    size_t             vlen = 0;
    const lxb_char_t *v = lxb_dom_element_get_attribute(lxb_dom_interface_element(node),
                                                        reinterpret_cast<const lxb_char_t *>(name),
                                                        std::strlen(name), &vlen);
    return v ? std::string(reinterpret_cast<const char *>(v), vlen) : std::string();
}

static bool node_is_iframe(lxb_dom_node_t *node)
{
    if(!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT) return false;
    size_t            len = 0;
    const lxb_char_t *tag = lxb_dom_element_local_name(lxb_dom_interface_element(node), &len);
    return tag && len == 6 && std::memcmp(tag, "iframe", 6) == 0;
}

// Stage 50: Sandbox is"allow-* list of spaces separated". Write properties without allow-scripts
// This means that scripts are completely off-limits; this corresponds to the semantic of the browser"empty Sandbox."
// 阶段50：sandbox 是"空格分隔的 allow-* 列表"。写了属性但没有 allow-scripts
// 就意味着脚本全禁；这与浏览器"空 sandbox 最严格"的语义一致。
static unsigned parse_sandbox_flags(const std::string &s)
{
    unsigned flags = 0;
    size_t   i     = 0;
    while(i < s.size())
    {
        while(i < s.size() && std::isspace((unsigned char) s[i])) i++;
        size_t j = i;
        while(j < s.size() && !std::isspace((unsigned char) s[j])) j++;
        std::string tok = s.substr(i, j - i);
        for(char &c : tok) c = (char) std::tolower((unsigned char) c);
        if(tok == "allow-scripts") flags |= kSandboxScripts;
        else if(tok == "allow-same-origin") flags |= kSandboxSameOrigin;
        else if(tok == "allow-forms") flags |= kSandboxForms;
        else if(tok == "allow-top-navigation" || tok == "allow-top-navigation-by-user-activation")
            flags |= kSandboxTopNav;
        else if(tok == "allow-popups" || tok == "allow-popups-to-escape-sandbox") flags |= kSandboxPopups;
        else if(tok == "allow-modals") flags |= kSandboxModals;
        else if(tok == "allow-pointer-lock") flags |= kSandboxPointer;
        i = j;
    }
    return flags;
}

// Http(s) scheme://host[:port]; file file:///; other empty strings.
// Same-source judgement only uses it and does not attempt to make the file page a real opaque origin.
// http(s) → scheme://host[:port]；file → file://；其它给空串。
// 同源判断只用它，不尝试把 file 页面做成真正 opaque origin。
static std::string url_origin(const std::string &url)
{
    if(url.compare(0, 7, "http://") == 0 || url.compare(0, 8, "https://") == 0)
    {
        std::string origin;
        if(serialize_http_origin(url, origin) != reflected_url_status::ok)
        {
            std::fprintf(stderr, "[origin] URL 解析失败：%s\n", url.c_str());
            return "null";
        }
        return origin;
    }
    if(url.compare(0, 7, "file://") == 0) return "file://";
    return std::string();
}

static std::string strip_query_hash(const std::string &url)
{
    size_t cut = url.find_first_of("?#");
    return cut == std::string::npos ? url : url.substr(0, cut);
}

static std::string url_dir(const std::string &url)
{
    std::string u = strip_query_hash(url);
    size_t      slash = u.find_last_of('/');
    if(slash == std::string::npos) return u;
    return u.substr(0, slash + 1);
}

static std::string local_path_to_file_url(std::string path)
{
    for(size_t i = 0; i < path.size(); i++)
        if(path[i] == '\\') path[i] = '/';
    if(path.compare(0, 8, "file:///") == 0) return path;
    if(path.size() >= 2 && std::isalpha((unsigned char) path[0]) && path[1] == ':')
        return "file:///" + path;
    if(!path.empty() && path[0] == '/') return "file://" + path;
    return path;
}

static std::string file_url_to_path(const std::string &url)
{
    if(url.compare(0, 8, "file:///") == 0) return url.substr(8);
    if(url.compare(0, 7, "file://") == 0) return url.substr(7);
    return url;
}

// Find charset (light version with main.c / host_api.cpp caliber) from the header/document.
// 从响应头/文档前 4KB 找 charset（与 main.c/host_api.cpp 同口径的轻量版）。
static bool find_charset(const char *s, int len, std::string &out)
{
    out.clear();
    if(!s || len <= 0) return false;
    for(int i = 0; i + 8 <= len; i++)
    {
        if(!((s[i] == 'c' || s[i] == 'C') && (s[i + 1] == 'h' || s[i + 1] == 'H') &&
             (s[i + 2] == 'a' || s[i + 2] == 'A') && (s[i + 3] == 'r' || s[i + 3] == 'R') &&
             (s[i + 4] == 's' || s[i + 4] == 'S') && (s[i + 5] == 'e' || s[i + 5] == 'E') &&
             (s[i + 6] == 't' || s[i + 6] == 'T')))
            continue;
        int j = i + 7;
        while(j < len && (s[j] == ' ' || s[j] == '\t')) j++;
        if(j >= len || s[j] != '=') continue;
        j++;
        while(j < len && (s[j] == ' ' || s[j] == '\t' || s[j] == '"' || s[j] == '\'')) j++;
        int k = j;
        while(k < len && (std::isalnum((unsigned char) s[k]) || s[k] == '-' || s[k] == '_' || s[k] == '.')) k++;
        if(k > j)
        {
            out.assign(s + j, (size_t) (k - j));
            for(char &c : out) c = (char) std::tolower((unsigned char) c);
            return true;
        }
    }
    return false;
}

static std::string decode_frame_body(const char *body, int len, const char *headers)
{
    if(!body || len <= 0) return std::string();
    std::string charset;
    bool        found = find_charset(headers, headers ? (int) std::strlen(headers) : 0, charset);
    if(!found || !webglance_text_encoding_supported(charset.c_str()))
    {
        int scan = len < 4096 ? len : 4096;
        found    = find_charset(body, scan, charset);
    }
    if(!found || charset.empty() || charset == "utf-8" || charset == "utf8")
        return std::string(body, (size_t) len);

    int  out_len = 0;
    char err[128] = {0};
    char *utf8 = webglance_text_to_utf8(body, len, charset.c_str(), &out_len, err, (int) sizeof err);
    if(!utf8)
    {
        std::fprintf(stderr, "[iframe] 子文档字符集解码失败（%s）：%s\n", charset.c_str(),
                     err[0] ? err : "未知错误");
        return std::string(body, (size_t) len);
    }
    std::string result(utf8, (size_t) out_len);
    std::free(utf8);
    return result;
}

static std::string resolve_frame_url(page *p, const std::string &src)
{
    if(src.empty() || src == "about:blank") return "about:blank";
    if(src.compare(0, 5, "blob:") == 0 || src.compare(0, 11, "javascript:") == 0 ||
       src.compare(0, 8, "srcdoc:") == 0)
        return src;
    if(src.compare(0, 8, "file:///") == 0 || src.compare(0, 7, "http://") == 0 ||
       src.compare(0, 8, "https://") == 0 || src.compare(0, 5, "data:") == 0)
        return src;
    if(!p || !p->cont) return src;
    std::string base = !p->document_url.empty() ? p->document_url : p->page_url;
    return p->cont->resolve_url(src.c_str(), base.c_str());
}

static bool load_frame_document(page *parent, const std::string &src, const std::string &srcdoc, bool srcdoc_present,
                                std::string &body_out, std::string &final_url_out)
{
    if(srcdoc_present)
    {
        body_out      = srcdoc;
        final_url_out = "about:srcdoc";
        return true;
    }
    if(src.empty() || src == "about:blank")
    {
        body_out      = "<!DOCTYPE html><html><head><meta charset=\"utf-8\"></head><body></body></html>";
        final_url_out = "about:blank";
        return true;
    }
    if(src.compare(0, 5, "blob:") == 0)
    {
        body_out = "<!DOCTYPE html><html><head><meta charset=\"utf-8\"></head><body></body></html>";
        final_url_out = src;
        return true;
    }
    if(src.compare(0, 11, "javascript:") == 0)
    {
        body_out = "<!DOCTYPE html><html><head><meta charset=\"utf-8\"></head><body></body></html>";
        final_url_out = "javascript:";
        return true;
    }

    char *body = nullptr;
    int   len = 0, status = 0;
    char *headers = nullptr;
    char *final_url = nullptr;
    char  err[256] = {0};
    int   rc = -1;

    if(src.compare(0, 7, "http://") == 0 || src.compare(0, 8, "https://") == 0)
    {
        // Iframe is the frame navigator: SameSite Lax does not allow cross-site cookies.
        // iframe 是子帧导航：SameSite Lax 不因它放行跨站 cookie。
        if(parent) mini_ele_cookie_set_context(parent->document_url.c_str(), "GET", 0);
        rc = mini_ele_http_request(src.c_str(), "GET", nullptr, nullptr, 0, 15000, &body, &len, &status,
                                   &headers, &final_url, err, (int) sizeof err);
    }
    else
    {
        std::string local = src;
        if(local.compare(0, 8, "file:///") == 0) local = file_url_to_path(local);
        rc = mini_ele_file_request(parent && parent->cont ? parent->cont->base_dir.c_str() : nullptr,
                                   local.c_str(), &body, &len, &status, &headers, err, (int) sizeof err);
    }

    // An empty successful response is still a document at the final redirect URL.
    // 成功的空响应仍是文档，其地址应保留重定向后的最终 URL。
    if(rc != 0 || !body || len < 0 || status < 200 || status >= 300)
    {
        std::fprintf(stderr, "[iframe] 子文档加载失败：%s（HTTP %d，%s）\n", src.c_str(), status,
                     err[0] ? err : "空响应");
        if(body) mini_ele_bytes_free(body);
        if(headers) mini_ele_bytes_free(headers);
        if(final_url) mini_ele_bytes_free(final_url);
        body_out      = "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>iframe error</title>"
                        "</head><body style=\"font:13px sans-serif;color:#888;padding:8px\">iframe 加载失败</body></html>";
        final_url_out = src;
        return false;
    }

    std::string charset;
    bool        found = find_charset(headers, headers ? (int) std::strlen(headers) : 0, charset);
    (void) found;
    body_out = decode_frame_body(body, len, headers);
    if(final_url && final_url[0]) final_url_out = final_url;
    else final_url_out = src;

    if(body) mini_ele_bytes_free(body);
    if(headers) mini_ele_bytes_free(headers);
    if(final_url) mini_ele_bytes_free(final_url);
    return true;
}

static void destroy_frames(page *p)
{
    if(!p) return;
    for(auto &f : p->frames)
    {
        if(f && f->child)
        {
            if(getenv("WEBGLANCE_DIAG"))
            {
                std::fprintf(stderr, "[iframe] 销毁 %s（depth=%d）\n", f->id.c_str(),
                             f->child->frame_depth);
                std::fflush(stderr);
            }
            page_destroy_internal(f->child);
            f->child = nullptr;
        }
    }
    p->frames.clear();
    p->hover_frame = p->active_frame = p->down_frame = nullptr;
    p->scroll_frame = nullptr;
    p->scroll_grab  = 0;
}

// Phase 50: Draw out the creation/reload of a"frame node à page". New and dynamic
// Src/srcdoc, sandbox changes take place here; id and proxy are kept when there are frama records.
// Replaces the slide only (equivalent to the frame navigation in the browser).
// 阶段50：把"一个 iframe 节点 → 子 page"的创建/重载抽出来。动态新增、动态改
// src/srcdoc、sandbox 变化都走这里；已有 frame 记录时保留 id 与代理身份，
// 只换掉子 page（等价于浏览器里的子帧导航）。
static embedded_frame *find_frame_node(page *p, lxb_dom_node_t *node)
{
    if(!p || !node) return nullptr;
    for(auto &f : p->frames)
        if(f && f->node == node) return f.get();
    return nullptr;
}

static void destroy_frame_child(page *p, embedded_frame *f)
{
    if(!f) return;
    if(p && p->js)
    {
        std::string code = "(function(){if(!globalThis.__wgFrameActive)globalThis.__wgFrameActive={};"
                           "globalThis.__wgFrameActive[" +
                           std::string("\"") + f->id + "\"]=false})()";
        char out[32] = {0};
        char err[128] = {0};
        mini_ele::js_eval_global_capture(p->js, code.c_str(), code.size(), "frame-active",
                                         out, (int) sizeof out, err, (int) sizeof err);
    }
    if(f->child)
    {
        page_destroy_internal(f->child);
        f->child = nullptr;
    }
    if(p)
    {
        if(p->hover_frame == f) p->hover_frame = nullptr;
        if(p->active_frame == f) p->active_frame = nullptr;
        if(p->down_frame == f) p->down_frame = nullptr;
        if(p->scroll_frame == f) p->scroll_frame = nullptr;
    }
}

static bool create_or_reload_frame(page *p, lxb_dom_node_t *node, embedded_frame *existing)
{
    if(!p || !node) return false;
    std::string src    = frame_attr(node, "src");
    std::string srcdoc = frame_attr(node, "srcdoc");
    bool        srcdoc_present = lxb_dom_element_has_attribute(lxb_dom_interface_element(node),
                                                              reinterpret_cast<const lxb_char_t *>("srcdoc"), 6);
    std::string sattr  = frame_attr(node, "sandbox");
    bool        s_present = !frame_attr(node, "sandbox").empty() ||
                            lxb_dom_element_has_attribute(lxb_dom_interface_element(node),
                                                          reinterpret_cast<const lxb_char_t *>("sandbox"),
                                                          7);
    unsigned sflags = s_present ? parse_sandbox_flags(sattr) : 0;
    std::string resolved = resolve_frame_url(p, src);
    std::string id;
    if(existing && !existing->id.empty())
        id = existing->id;
    else
    {
        char buf[64];
        std::snprintf(buf, sizeof buf, "frame-%p", (void *) node);
        id = buf;
    }
    if(p->js)
    {
        std::string code = "(function(){if(!globalThis.__wgFrameActive)globalThis.__wgFrameActive={};"
                           "globalThis.__wgFrameActive[" + std::string("\"") + id + "\"]=true})()";
        char out[32] = {0};
        char err[128] = {0};
        mini_ele::js_eval_global_capture(p->js, code.c_str(), code.size(), "frame-active",
                                         out, (int) sizeof out, err, (int) sizeof err);
    }

    std::string body, final_url;
    bool        loaded = load_frame_document(p, resolved, srcdoc, srcdoc_present, body, final_url);

    std::string base_dir, request_base, document_url;
    if(final_url.compare(0, 7, "http://") == 0 || final_url.compare(0, 8, "https://") == 0)
    {
        base_dir     = url_dir(final_url);
        request_base = base_dir;
        document_url = final_url;
    }
    else if(final_url.compare(0, 7, "file://") == 0)
    {
        std::string path = file_url_to_path(final_url);
        base_dir         = url_dir(local_path_to_file_url(path));
        base_dir         = file_url_to_path(base_dir);
        document_url     = local_path_to_file_url(path);
    }
    else if(final_url.compare(0, 5, "blob:") == 0)
    {
        base_dir     = p->cont ? p->cont->base_dir : "";
        document_url = final_url;
    }
    else if(final_url.compare(0, 11, "javascript:") == 0)
    {
        base_dir     = p->cont ? p->cont->base_dir : "";
        document_url = final_url;
    }
    else if(srcdoc_present && p->cont)
    {
        base_dir     = p->cont->base_dir;
        document_url = "about:srcdoc";
    }
    else if(p->cont)
    {
        base_dir = p->cont->base_dir;
    }

    int iw = 300, ih = 150;
    std::string ws = frame_attr(node, "width");
    std::string hs = frame_attr(node, "height");
    if(!ws.empty() && ws.back() != '%') iw = std::atoi(ws.c_str());
    if(!hs.empty() && hs.back() != '%') ih = std::atoi(hs.c_str());
    if(iw <= 0) iw = 300;
    if(ih <= 0) ih = 150;

    page_options opts{};
    opts.font_family       = p->cont ? p->cont->font_family.c_str() : nullptr;
    opts.default_font_size = p->cont ? p->cont->default_font_size : 16;
    opts.background        = p->background;
    opts.parser            = 1;
    opts.base_dir          = base_dir.empty() ? nullptr : base_dir.c_str();
    opts.request_base      = request_base.empty() ? nullptr : request_base.c_str();
    opts.document_url      = document_url.empty() ? nullptr : document_url.c_str();
    // Sandbox does not have allow-scripts: not even JS engines are built, and scripts and event echoes do not exist.
    // sandbox 没有 allow-scripts：连 JS 引擎都不建，脚本与事件回调都不存在。
    opts.disable_scripts   = (s_present && !(sflags & kSandboxScripts)) ? 1 : 0;
    opts.sandbox_present   = s_present ? 1 : 0;
    opts.sandbox_flags     = sflags;

    page *child = page_create_internal(body.c_str(), iw, ih, &opts, p, id.c_str(), p->frame_depth + 1);
    if(!child)
    {
        std::fprintf(stderr, "[iframe] 子 page 创建失败：%s\n", resolved.c_str());
        return false;
    }
    child->parent_page    = p;
    child->frame_id       = id;
    child->sandbox_present = s_present ? 1 : 0;
    child->sandbox_flags   = sflags;
    // Without allow-same-origin's Sandbox frame by opaque origin processing: parent page cannot read DOM,
    // PostMessage's origin is"null". There are allow-same-origin to follow the real origin.
    // 没有 allow-same-origin 的 sandbox 子帧按 opaque origin 处理：父页不能读 DOM，
    // postMessage 的 origin 是 "null"。有 allow-same-origin 才沿用真实 origin。
    child->opaque_origin = (s_present && !(sflags & kSandboxSameOrigin)) ? 1 : 0;
    if(child->opaque_origin) child->origin = "null";

    if(existing)
    {
        destroy_frame_child(p, existing);
        existing->child          = child;
        existing->src            = resolved;
        existing->srcdoc         = srcdoc;
        existing->srcdoc_present = srcdoc_present;
        existing->origin         = child->origin;
        existing->sandbox_present = s_present ? 1 : 0;
        existing->sandbox_flags   = sflags;
        existing->opaque_origin   = child->opaque_origin;
        existing->failed          = loaded ? 0 : 1;
        std::fprintf(stderr, "[iframe] 子帧重载 %s：%s（%dx%d，depth=%d）\n", id.c_str(),
                     resolved.c_str(), iw, ih, child->frame_depth);
    }
    else
    {
        std::unique_ptr<embedded_frame> f(new embedded_frame());
        f->node            = node;
        f->child           = child;
        f->id              = id;
        f->src             = resolved;
        f->srcdoc          = srcdoc;
        f->srcdoc_present  = srcdoc_present;
        f->origin          = child->origin;
        f->sandbox_present = s_present ? 1 : 0;
        f->sandbox_flags   = sflags;
        f->opaque_origin   = child->opaque_origin;
        f->failed          = loaded ? 0 : 1;
        p->frames.push_back(std::move(f));
        std::fprintf(stderr, "[iframe] 子帧 %s：%s（%dx%d，depth=%d）\n", id.c_str(),
                     resolved.c_str(), iw, ih, child->frame_depth);
    }
    return true;
}

static bool frame_descriptor_changed(page *p, lxb_dom_node_t *node, embedded_frame *f)
{
    if(!p || !node || !f) return false;
    std::string src    = frame_attr(node, "src");
    std::string srcdoc = frame_attr(node, "srcdoc");
    bool        srcdoc_present = lxb_dom_element_has_attribute(lxb_dom_interface_element(node),
                                                              reinterpret_cast<const lxb_char_t *>("srcdoc"), 6);
    std::string sattr  = frame_attr(node, "sandbox");
    bool        s_present = lxb_dom_element_has_attribute(lxb_dom_interface_element(node),
                                                         reinterpret_cast<const lxb_char_t *>("sandbox"), 7);
    unsigned    sflags = s_present ? parse_sandbox_flags(sattr) : 0;
    std::string resolved = resolve_frame_url(p, src);
    return f->src != resolved || f->srcdoc != srcdoc || f->srcdoc_present != srcdoc_present ||
           f->sandbox_present != (s_present ? 1 : 0) ||
           f->sandbox_flags != sflags;
}

// Phase 49/50: Scan the frame in parent page DOM, sync the specter tree with DOM status:
// - DOM There is also no record of new construction;
// - The records are still in, DOM are gone and destroyed and removed;
// - src / srcdoc / sandbox changed id.
// This will give effect to the creation Element/appendChild/removeChild/setAtribute and will no longer be swept only once at first loading.
// 阶段49/50：扫描父页 DOM 里的 iframe，按 DOM 现状同步子帧树：
// - DOM 里还有、记录没有 → 新建；
// - 记录还在、DOM 里没了 → 销毁并移除；
// - src / srcdoc / sandbox 变了 → 重载子 page，保留 id。
// 这样 createElement/appendChild/removeChild/setAttribute 都能生效，不再只在首次载入时扫一次。
static void sync_iframes(page *p)
{
    if(!p || !p->lex) return;

    std::vector<lxb_dom_node_t *> nodes;
    std::vector<lxb_dom_node_t *> stack;
    stack.push_back(lxb_dom_interface_node(&p->lex->dom_document));
    while(!stack.empty())
    {
        lxb_dom_node_t *node = stack.back();
        stack.pop_back();
        if(node_is_iframe(node)) nodes.push_back(node);
        for(lxb_dom_node_t *c = node->last_child; c; c = c->prev)
        {
            if(node_is_iframe(node)) continue;
            stack.push_back(c);
        }
    }

    // Delete the Africa (and its entire page) that has been separated.
    // 先删掉已经脱离 DOM 的 frame（以及它整棵子 page）。
    for(size_t i = 0; i < p->frames.size();)
    {
        embedded_frame *f = p->frames[i].get();
        bool alive = false;
        for(lxb_dom_node_t *n : nodes)
            if(f && f->node == n) { alive = true; break; }
        if(!alive)
        {
            destroy_frame_child(p, f);
            p->frames.erase(p->frames.begin() + (std::ptrdiff_t) i);
            continue;
        }
        ++i;
    }

    const int kMaxFrames = 16;
    for(lxb_dom_node_t *node : nodes)
    {
        embedded_frame *f = find_frame_node(p, node);
        if(f)
        {
            if(frame_descriptor_changed(p, node, f) && create_or_reload_frame(p, node, f) && p->js)
                mini_ele::js_queue_frame_load(p->js, node);
            continue;
        }
        if((int) p->frames.size() >= kMaxFrames)
        {
            std::fprintf(stderr, "[iframe] 单页超过 %d 个 iframe，忽略剩余\n", kMaxFrames);
            break;
        }
        if(create_or_reload_frame(p, node, nullptr) && p->js)
            mini_ele::js_queue_frame_load(p->js, node);
    }
    std::sort(p->frames.begin(), p->frames.end(),
              [&nodes](const std::unique_ptr<embedded_frame> &a,
                       const std::unique_ptr<embedded_frame> &b) {
                  return std::find(nodes.begin(), nodes.end(), a->node) <
                         std::find(nodes.begin(), nodes.end(), b->node);
              });
}

// Compatible with old calls:"Sync"at first page.
// 兼容旧调用点：首次建页时就是"同步一遍"。
static void load_iframes(page *p)
{
    sync_iframes(p);
}


// The text of `<title>…</title>` from the HTML source code (leaves at the end, breaks lines, solves several common entities).
// Why don't you take from DOM : Lexbor is different from the tree of the gumbo two paths, and the title appears only once,
// The source code is the same for both paths and does not need to borrow the DOM pointer.
// Known limits: JS later modified document.title will not be reflected in the window title.
// 从 HTML 源码里取 `<title>…</title>` 的文本（去首尾空白、压掉换行、解几个常见实体）。
// 为什么不从 DOM 取：lexbor 与 gumbo 两条路径的树不一样，而标题只在 <head> 出现一次，
// 扫源码对两条路径都一样准，也不用把 DOM 指针借出来（R1 不碰第三方源码）。
// 已知限制：JS 后来改 document.title 不会反映到窗口标题。
static void extract_title(const char *html, char *out, size_t cap)
{
    if(!out || cap < 2) return;
    out[0] = '\0';
    if(!html) return;

    const char *p = nullptr;
    for(const char *s = html; *s; ++s)
    {
        if(s[0] == '<' && (s[1] == 't' || s[1] == 'T') && (s[2] == 'i' || s[2] == 'I') &&
           (s[3] == 't' || s[3] == 'T') && (s[4] == 'l' || s[4] == 'L') && (s[5] == 'e' || s[5] == 'E'))
        {
            p = s + 6;
            break;
        }
    }
    if(!p) return;

    const char *gt = std::strchr(p, '>');
    if(!gt) return;
    ++gt;

    size_t n = 0;
    for(const char *s = gt; *s && n + 1 < cap; ++s)
    {
        // Close the HTML title element
        // 关闭 HTML title 元素
        if(*s == '<') break;
        unsigned char c = (unsigned char) *s;
        if(c == '\r' || c == '\n' || c == '\t') c = ' ';
        // Crush continuous blanks and headspaces
        // 压掉连续空白与首空格
        if(c == ' ' && (n == 0 || out[n - 1] == ' ')) continue;
        if(c == '&')
        {
            // Only five of the most common entities were identified and one was not recognized as being retained.
            // 只认五个最常见的实体，认不出就原样保留一个 '&'
            struct
            {
                const char *ent;
                char        ch;
            } ents[] = {{"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&#39;", '\''}};
            bool hit = false;
            for(auto &e : ents)
            {
                size_t len = std::strlen(e.ent);
                if(std::strncmp(s, e.ent, len) == 0)
                {
                    out[n++] = e.ch;
                    s += len - 1;
                    hit = true;
                    break;
                }
            }
            if(hit) continue;
        }
        out[n++] = (char) c;
    }
    while(n > 0 && out[n - 1] == ' ') --n;
    out[n] = '\0';
}

/* ------------------------------ 阶段7：JS 读写的滚动位置 ------------------------------ */

// JS Layer scrollTop can only enter and exit the page layer through these three echoes (js_dom do not know litehtml, R2).
// The"Incremental"interface for writing walk-through page_scroll, where all the pick-up, stamping, hair scroll events are completed.
// JS 层的 scrollTop 只能通过这三个回调进出页面层（js_dom 不认识 litehtml，R2）。
// 写入一律走 page_scroll 的"增量"接口，夹取、标脏、发 scroll 事件都在那一处完成。
static int host_scroll_y(void *user)
{
    page *p = static_cast<page *>(user);
    return p ? p->scroll_y : 0;
}

static int host_scroll_max(void *user)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->doc) return 0;
    int max_scroll = (int) p->doc->height() - p->height;
    return max_scroll < 0 ? 0 : max_scroll;
}

static void host_set_scroll_y(void *user, int y)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->doc) return;
    if(y < 0) y = 0;
    int max_scroll = host_scroll_max(user);
    if(y > max_scroll) y = max_scroll;
    // It returns to zero when nothing changes. It doesn't get dirty.
    // 无变化时它自己返回 0，不会白标脏
    page_scroll(p, y - p->scroll_y);
}

/* ------------------------------ 阶段4.5：脏矩形 ------------------------------ */

// Fullscreen dirty: roll, resize, window re-exposure all go here; DOM Reconstruction only goes back here when"the change is too big"
// 整屏脏：滚动、resize、窗口重新暴露都走这里；DOM 重建只在"变化面过大"时退回到这里
static void dirty_all(page *p, const char *why)
{
    if(!p) return;
    p->dirty           = 1;
    p->dirty_full      = 1;
    // The screen is full. The rectangle list is meaningless.
    // 整屏了，矩形列表没有意义
    p->dirty_rect_count = 0;
    p->dirty_scroll    = 0;
    if(why) p->dirty_why = why;
}

// The entire page is devoted to scrolling: the whole screen is dirty, but marked"moveable".
// Open a single entrance instead of a string because"rolling"is the reason why a change in the script will make the blit silent.
// And this failure is not visible on the screen (just a little slower).
// 整页滚动专用：整屏脏，但标记成"可搬"。
// 单独开一个入口而不是比字符串，是因为"滚动"这个原因文案改一次就会让 blit 悄悄失效，
// 而这种失效在画面上一时看不出来（只是慢一点）。
static void dirty_all_scroll(page *p)
{
    dirty_all(p, "滚动");
    p->dirty_scroll = 1;
}

// Stage 15, piece two: polyrecular dirty zone. The two rectangles are merged.
// The 2 px stitches are designed to prevent"a dirty one in every word in the input box"from blowing up eight slots of this small change in high frequency.
// The merger itself would rather draw a little more than leave it out: a pixel missing is not matching the whole screen.
// 阶段15 第二片：多矩形脏区。两个矩形"碰到"（含 2 px 以内的缝）就合并——
// 缝 2 px 是为了不让"输入框里每敲一个字都前后各脏一条"这种高频小变化撑爆 8 个槽。
// 合并本身宁可多画一点，也不能漏画：漏一个像素就是和整屏重绘对不上。
static bool dirty_rect_hit(const page::dirty_rect &a, const page::dirty_rect &b)
{
    const int gap = 2;
    return !(a.x1 + gap < b.x0 || b.x1 + gap < a.x0 || a.y1 + gap < b.y0 || b.y1 + gap < a.y0);
}

static void dirty_rect_join(page::dirty_rect &a, const page::dirty_rect &b)
{
    if(b.x0 < a.x0) a.x0 = b.x0;
    if(b.y0 < a.y0) a.y0 = b.y0;
    if(b.x1 > a.x1) a.x1 = b.x1;
    if(b.y1 > a.y1) a.y1 = b.y1;
}

// Repeat and drop the rectangle that touches each other in the list until there's no pair.
// 把列表里互相碰到的矩形反复并掉，直到没有一对相交
static void dirty_rect_compact(page *p)
{
    for(int i = 0; i < p->dirty_rect_count; i++)
    {
        for(int j = i + 1; j < p->dirty_rect_count;)
        {
            if(!dirty_rect_hit(p->dirty_rects[i], p->dirty_rects[j]))
            {
                j++;
                continue;
            }
            dirty_rect_join(p->dirty_rects[i], p->dirty_rects[j]);
            p->dirty_rects[j] = p->dirty_rects[p->dirty_rect_count - 1];
            p->dirty_rect_count--;
            // And when it's done, it's bigger, and the first one's gonna have to be retried.
            // 并完之后面积变大，前面的也要重新判一次
            j = i + 1;
        }
    }
}

// The rectangles of the coordinates of the view mouths are entered into the dirty zone; they are simply discarded outside the sights.
// 视口坐标的矩形并进脏区；完全在视口外就丢弃
static void dirty_union_view(page *p, int x0, int y0, int x1, int y1)
{
    if(!p || !p->doc) return;

    if(x0 < 0) x0 = 0;
    if(y0 < 0) y0 = 0;
    if(x1 > p->width) x1 = p->width;
    if(y1 > p->height) y1 = p->height;
    if(x1 <= x0 || y1 <= y0) return;

    // It's a whole screen. No more rectangles.
    // 已经是整屏，不用再记矩形
    if(p->dirty_full) return;

    page::dirty_rect r = { x0, y0, x1, y1 };

    // See if you can go directly into an existing rectangle (most commonly: twice before and after the same button)
    // 先看能不能直接并进某个已有矩形（最常见的情况：同一个按钮的 hover 前后两次）
    for(int i = 0; i < p->dirty_rect_count; i++)
    {
        if(dirty_rect_hit(p->dirty_rects[i], r))
        {
            dirty_rect_join(p->dirty_rects[i], r);
            dirty_rect_compact(p);
            p->dirty = 1;
            return;
        }
    }

    if(p->dirty_rect_count < 8)
    {
        p->dirty_rects[p->dirty_rect_count++] = r;
        p->dirty = 1;
        return;
    }

    // Eight chutes are full: the one with the"minim."It's much more gentle than"go back":
    // The chute itself usually means that the screen has been spent more or less, but at one time it still covers only one area.
    // 8 个槽都满了：并进"长完最小"的那个。这比"直接退整屏"温和得多：
    // 满槽本身通常意味着屏幕已经花得差不多，但并一次往往仍然只覆盖一块区域。
    int       best      = 0;
    long long best_cost = -1;
    for(int i = 0; i < p->dirty_rect_count; i++)
    {
        page::dirty_rect u = p->dirty_rects[i];
        dirty_rect_join(u, r);
        long long area_u  = (long long) (u.x1 - u.x0) * (u.y1 - u.y0);
        long long area_i  = (long long) (p->dirty_rects[i].x1 - p->dirty_rects[i].x0) *
                            (p->dirty_rects[i].y1 - p->dirty_rects[i].y0);
        long long cost = area_u - area_i;
        if(best_cost < 0 || cost < best_cost)
        {
            best_cost = cost;
            best      = i;
        }
    }
    dirty_rect_join(p->dirty_rects[best], r);
    dirty_rect_compact(p);
    p->dirty = 1;
}

// Sitehtml is given to a box with** document coordinates** minus scroll_y for visual mouth coordinates
// litehtml 给的是**文档坐标**的盒子，减 scroll_y 换成视口坐标
static void dirty_doc_box(page *p, const position &box)
{
    if(!p) return;
    int x0 = (int) box.x;
    int y0 = (int) box.y - p->scroll_y;
    dirty_union_view(p, x0, y0, x0 + (int) box.width, y0 + (int) box.height);
}

/* ------------------------------ 阶段49：iframe 几何 / 合成 / 命中 ------------------------------ */

struct frame_box
{
    int x = 0, y = 0, w = 0, h = 0;
};

static bool frame_box_for(page *p, embedded_frame *f, frame_box &out)
{
    if(!p || !p->doc || !f || !f->node) return false;
    litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, f->node);
    if(!el) return false;
    std::shared_ptr<litehtml::render_item> ri = el->get_render_item();
    if(!ri) return false;
    position placement = ri->get_placement();
    out.x = (int) placement.x;
    out.y = (int) placement.y;
    out.w = (int) ri->pos().width;
    out.h = (int) ri->pos().height;
    return out.w > 0 && out.h > 0;
}

// Whether or not the pointer falls into the contents box of a frame; the local coordinates to the subpage are attached when hit.
// 指针是否落在某个 iframe 的内容盒里；命中时顺带给子页本地坐标。
static embedded_frame *frame_at(page *p, int x, int y, int *local_x, int *local_y)
{
    if(!p) return nullptr;
    for(auto &f : p->frames)
    {
        frame_box b;
        if(!frame_box_for(p, f.get(), b)) continue;
        int top = b.y - p->scroll_y;
        if(x >= b.x && x < b.x + b.w && y >= top && y < top + b.h)
        {
            if(local_x) *local_x = x - b.x;
            if(local_y) *local_y = y - top;
            return f.get();
        }
    }
    return nullptr;
}

static void dirty_frame(page *p, embedded_frame *f)
{
    if(!p || !f) return;
    frame_box b;
    if(!frame_box_for(p, f, b)) return;
    int y = b.y - p->scroll_y;
    dirty_union_view(p, b.x, y, b.x + b.w, y + b.h);
}

// Stage 50: The frame has its own vertical scrollbar. 12 px width, covered to the right of content (overlay style, and modern)
// Move WebView same) without changing the width of the subpage view; target by thumb ratio when drag.
// 阶段50：子帧自己的竖向滚动条。宽度 12px，盖在内容右侧（overlay 风格，和现代
// 移动 WebView 一致），不改变子页 viewport 宽度；拖动时按拇指比例算目标 scroll_y。
static int frame_scrollbar_width(const embedded_frame *f)
{
    return f && f->child && host_scroll_max(f->child) > 0 ? 12 : 0;
}

static void frame_scrollbar_geom(page *p, embedded_frame *f, frame_box b, int *thumb_y, int *thumb_h)
{
    (void) p;
    int maxs = (f && f->child) ? host_scroll_max(f->child) : 0;
    if(maxs <= 0)
    {
        *thumb_y = *thumb_h = 0;
        return;
    }
    int track_h = b.h;
    int h       = (int) ((long long) track_h * track_h / (track_h + maxs));
    if(h < 24) h = 24;
    if(h > track_h) h = track_h;
    int top = 0;
    if(track_h > h && maxs > 0)
        top = (int) ((long long) (f->child->scroll_y) * (track_h - h) / maxs);
    if(top < 0) top = 0;
    if(top > track_h - h) top = track_h - h;
    // Relative position in orbit
    // 轨道内相对位置
    *thumb_y = top;
    *thumb_h = h;
}

static void draw_frame_scrollbar(uint32_t *pixels, int stride_px, page *p, embedded_frame *f,
                                 frame_box b, int ox, int oy)
{
    int sw = frame_scrollbar_width(f);
    if(!pixels || sw <= 0) return;
    int sx = ox + b.w - sw;
    int sy = oy;
    int ey = oy + b.h;
    for(int y = sy; y < ey; y++)
    {
        uint32_t *row = pixels + (size_t) y * (size_t) stride_px + (size_t) sx;
        for(int x = 0; x < sw; x++) row[x] = 0xFFE8E8E8u;
    }
    int ty = 0, th = 0;
    frame_scrollbar_geom(p, f, b, &ty, &th);
    for(int y = sy + ty; y < sy + ty + th; y++)
    {
        uint32_t *row = pixels + (size_t) y * (size_t) stride_px + (size_t) sx;
        for(int x = 0; x < sw; x++) row[x] = 0xFF9A9A9Au;
    }
}

// Returns frama when the neutron frame scrolls and gives the pointer a part y in orbit.
// 命中子帧滚动条时返回 frame，并给出指针在轨道内的局部 y。
static embedded_frame *frame_scrollbar_at(page *p, int x, int y, int *local_y)
{
    if(!p) return nullptr;
    for(auto &f : p->frames)
    {
        frame_box b;
        if(!f || !frame_box_for(p, f.get(), b)) continue;
        int sw = frame_scrollbar_width(f.get());
        if(sw <= 0) continue;
        int sy = b.y - p->scroll_y;
        if(x >= b.x + b.w - sw && x < b.x + b.w && y >= sy && y < sy + b.h)
        {
            if(getenv("WEBGLANCE_DIAG"))
                std::fprintf(stderr, "[diag] scrollbar hit %s x=%d y=%d box=%d,%d %dx%d sw=%d\n",
                             f->id.c_str(), x, y, b.x, sy, b.w, b.h, sw);
            if(local_y) *local_y = y - sy;
            return f.get();
        }
    }
    return nullptr;
}

// Drag to target by thumb position ratio scroll_y; point orbital blanks jump the thumb center to the pointer.
// 拖动时按"拇指位置 → 比例"算目标 scroll_y；点轨道空白则先把拇指中心跳到指针处。
static int frame_scrollbar_drag_to(page *p, embedded_frame *f, int local_y, int grab)
{
    if(!p || !f || !f->child) return 0;
    frame_box b;
    if(!frame_box_for(p, f, b)) return 0;
    int maxs = host_scroll_max(f->child);
    if(maxs <= 0) return 0;
    int ty = 0, th = 0;
    frame_scrollbar_geom(p, f, b, &ty, &th);
    int top = local_y - grab;
    if(top < 0) top = 0;
    if(top > b.h - th) top = b.h - th;
    int target = (b.h > th) ? (int) ((long long) top * maxs / (b.h - th)) : 0;
    int delta  = target - f->child->scroll_y;
    if(delta == 0) return 0;
    page_scroll(f->child, delta);
    dirty_frame(p, f);
    return 1;
}


// Draw a subpage to the father's buffer. (a) A completely visible and dirty area covering the whole block is painted directly into the father ' s buffer (zero copy);
// Otherwise, a temporary buffer will be drawn and the cross-copy will be drawn to ensure that part of the view/local dirty area does not cross the border.
// 把子页画到父缓冲。完全可见且脏区覆盖整块时直接画进父缓冲（零拷贝）；
// 否则先画到临时缓冲再按交集拷贝，保证部分滚出视口/局部脏区不越界。
static void draw_frames(page *p, uint32_t *pixels, int width, int height, int stride_px,
                        int clip_x0, int clip_y0, int clip_x1, int clip_y1)
{
    if(!p || !pixels || width <= 0 || height <= 0) return;
    for(auto &f : p->frames)
    {
        if(!f || !f->child) continue;
        frame_box b;
        if(!frame_box_for(p, f.get(), b)) continue;
        int sx = b.x;
        int sy = b.y - p->scroll_y;
        int ix0 = std::max(clip_x0, sx);
        int iy0 = std::max(clip_y0, sy);
        int ix1 = std::min(clip_x1, sx + b.w);
        int iy1 = std::min(clip_y1, sy + b.h);
        ix0     = std::max(ix0, 0);
        iy0     = std::max(iy0, 0);
        ix1     = std::min(ix1, width);
        iy1     = std::min(iy1, height);
        if(ix0 >= ix1 || iy0 >= iy1) continue;

        if(f->child->width != b.w || f->child->height != b.h)
            page_set_viewport(f->child, b.w, b.h);

        bool direct = (sx >= 0 && sy >= 0 && sx + b.w <= width && sy + b.h <= height &&
                       ix0 == sx && iy0 == sy && ix1 == sx + b.w && iy1 == sy + b.h);
        if(direct)
        {
            page_render(f->child, pixels + (size_t) sy * (size_t) stride_px + (size_t) sx, b.w, b.h,
                        stride_px);
            draw_frame_scrollbar(pixels, stride_px, p, f.get(), b, sx, sy);
        }
        else
        {
            std::vector<uint32_t> tmp((size_t) b.w * (size_t) b.h, 0xFFFFFFFFu);
            page_render(f->child, tmp.data(), b.w, b.h, b.w);
            draw_frame_scrollbar(tmp.data(), b.w, p, f.get(), b, 0, 0);
            int copy_w = ix1 - ix0;
            for(int row = iy0; row < iy1; row++)
            {
                uint32_t *dst = pixels + (size_t) row * (size_t) stride_px + (size_t) ix0;
                uint32_t *src = tmp.data() + (size_t) (row - sy) * (size_t) b.w + (size_t) (ix0 - sx);
                std::memcpy(dst, src, (size_t) copy_w * sizeof(uint32_t));
            }
        }
    }
}

/* ------------------------------ 阶段8：重建后的局部重绘 ------------------------------ */

static void grow_with_descendants(const litehtml::element *el, int &x0, int &y0, int &x1, int &y1);

// Snapshot: Write down"Lexbor Node →Fingerprint of Content"
// It must be taken after render().
// 拍快照：把"Lexbor 节点 → 当前盒子 + 内容指纹"记下来。
// 必须在 render() 之后拍（render 之前所有盒子的坐标都是 0）。
static void snap_take(page *p)
{
    if(!p) return;
    p->snap.clear();
    p->snap.reserve(p->map.size());
    for(auto &kv : p->map)
    {
        position box = kv.first->get_placement();
        page_snap s;
        s.node = kv.second;
        s.x    = (int) box.x;
        s.y    = (int) box.y;
        s.w    = (int) box.width;
        s.h    = (int) box.height;
        s.sig  = mini_ele::lexbor_node_signature(kv.second);
        s.sx0  = s.x;
        s.sy0  = s.y;
        s.sx1  = s.x + s.w;
        s.sy1  = s.y + s.h;
        grow_with_descendants(kv.first, s.sx0, s.sy0, s.sx1, s.sy1);
        p->snap.push_back(s);
    }
}

// Stage 8: an element"where to actually paint"= its own box poaching the box of all offspring.
// It's not enough to look at one's own box: when there's a long text in the box that doesn't change lines, the font spills out its own box.
// (events.html The button is so that 996 pixels are actually detected. Text clips are its sub-elements.
// The box of the sub-element is the true extent of the font.
// 阶段8：一个元素"实际画到哪儿"= 自己的盒子 ∪ 所有后代的盒子。
// 只看自己的盒子不够：定宽盒子里有没换行的长文本时，字形会溢出自己的盒子
// （events.html 的按钮就是这样，实测漏掉 996 个像素）。文本片段是它的子元素，
// 子元素的盒子才是字形的真实范围。
static void grow_with_descendants(const litehtml::element *el, int &x0, int &y0, int &x1, int &y1)
{
    if(!el) return;
    position box = el->get_placement();
    int      bx0 = (int) box.x, by0 = (int) box.y;
    int      bx1 = bx0 + (int) box.width, by1 = by0 + (int) box.height;
    if(bx0 < x0) x0 = bx0;
    if(by0 < y0) y0 = by0;
    if(bx1 > x1) x1 = bx1;
    if(by1 > y1) y1 = by1;
    for(const auto &child : el->children())
    {
        grow_with_descendants(child.get(), x0, y0, x1, y1);
    }
}

// Compare the new layout with the snapshot, and turn"the changed place"into a dirty zone. returns 1 which indicates something to redraw.
// Two"changed"sentences: box coordinates/sizes changed (renumbered) or fingerprints changed (text/style/ attribute changed).
// Why don't you just look at the box:"3"in the box is changed to"4", the box is exactly the same, only the font changes --
// That's only a fingerprint that can be seen, and it happens to be the most common timer counter.
// 拿新布局跟快照比，把"变了的地方"并成一块脏区。返回 1 表示有东西要重画。
// 判"变了"的两条：盒子坐标/尺寸变了（重排），或指纹变了（文字/样式/属性变了）。
// 为什么不只看盒子：定宽盒子里把 "3" 改成 "4"，盒子一模一样，只有字形变了——
// 那种情况只有指纹能看出来，而它恰好是定时器计数器最常见的样子。
static int dirty_from_diff(page *p)
{
    if(!p || !p->doc) return 0;

    size_t n_old = p->snap.size();

    // Node pointer → Quick check subscript; Lexbor pointer remains the same between reconstructions and can directly be key
    // 节点指针 → 快照下标；Lexbor 节点的指针在两次重建之间不变，可以直接当 key
    std::unordered_map<lxb_dom_node_t *, size_t> index;
    index.reserve(n_old * 2 + 8);
    for(size_t i = 0; i < n_old; ++i)
    {
        if(p->snap[i].node) index.emplace(p->snap[i].node, i);
    }

    int  changed = 0, added = 0, removed = 0;
    bool any     = false;
    int  ux0 = 0, uy0 = 0, ux1 = 0, uy1 = 0;
    auto grow = [&](int x, int y, int w, int h) {
        if(w <= 0 || h <= 0) return;
        if(!any)
        {
            ux0 = x;
            uy0 = y;
            ux1 = x + w;
            uy1 = y + h;
            any = true;
            return;
        }
        if(x < ux0) ux0 = x;
        if(y < uy0) uy0 = y;
        if(x + w > ux1) ux1 = x + w;
        if(y + h > uy1) uy1 = y + h;
    };

    std::vector<char> seen(n_old, 0);

    for(auto &kv : p->map)
    {
        position box = kv.first->get_placement();
        int      x = (int) box.x, y = (int) box.y, w = (int) box.width, h = (int) box.height;
        uint32_t sig = mini_ele::lexbor_node_signature(kv.second);

        auto it = index.find(kv.second);
        if(it == index.end())
        {
            // Emerging elements (script inserted)
            // 新出现的元素（脚本插进来的）
            ++added;
            int ax0 = x, ay0 = y, ax1 = x + w, ay1 = y + h;
            grow_with_descendants(kv.first, ax0, ay0, ax1, ay1);
            grow(ax0, ay0, ax1 - ax0, ay1 - ay0);
            continue;
        }
        page_snap &o = p->snap[it->second];
        seen[it->second] = 1;
        if(o.x != x || o.y != y || o.w != w || o.h != h)
        {
            ++changed;
            // If you don't redraw the old positions, the old ones will stay. Land
            // 旧位置（含旧子树溢出的部分）要是不重画，旧内容会留在原地
            grow(o.sx0, o.sy0, o.sx1 - o.sx0, o.sy1 - o.sy0);
            int nx0 = x, ny0 = y, nx1 = x + w, ny1 = y + h;
            grow_with_descendants(kv.first, nx0, ny0, nx1, ny1);
            grow(nx0, ny0, nx1 - nx0, ny1 - ny0);
        } else if(o.sig != sig)
        {
            ++changed;
            int nx0 = x, ny0 = y, nx1 = x + w, ny1 = y + h;
            grow_with_descendants(kv.first, nx0, ny0, nx1, ny1);
            grow(nx0, ny0, nx1 - nx0, ny1 - ny0);
        }
    }
    for(size_t i = 0; i < n_old; ++i)
    {
        if(!seen[i] && p->snap[i].node)
        {
            // Elements deleted by script
            // 被脚本删掉的元素
            ++removed;
            grow(p->snap[i].sx0, p->snap[i].sy0, p->snap[i].sx1 - p->snap[i].sx0,
                 p->snap[i].sy1 - p->snap[i].sy0);
        }
    }

    // It was rebuilt, but it didn't change a bit.
    // 重建了，但画面上一点没变——连重绘都省了
    if(!any) return 0;

    // Left 2 px on edge: text drops/anti-saw teeth go beyond one or two pixels in the box (real events.html button) Along
    // One row of two pixels outside the dirt zone, and without that amount, an old side.
    // 边缘留 2 px：文字的降部/抗锯齿会超出盒子一两像素（实测 events.html 的按钮下沿
    // 正好在脏区外多出 1 行 2 个像素），不留这点余量就会留下一条旧边。
    ux0 -= 2;
    uy0 -= 2;
    ux1 += 2;
    uy1 += 2;

    int w = ux1 - ux0, h = uy1 - uy0;
    // The change is too big to turn back the whole screen: dozens of small boxes have been put together and put together without being cheaper than a whole screen.
    // And there's no such thing as a whole page reorder.
    // 变化面太大就退回整屏：几十个小盒子拼出来的并集反而不比一次整屏便宜，
    // 而且这种"页面整体重排"的场景本来就没有局部可画
    long area = (long) w * (long) h;
    bool full = area > (long) p->width * (long) p->height * 6L / 10L;
    if(full)
    {
        dirty_all(p, "DOM 重建（变化面过大）");
    } else
    {
        dirty_union_view(p, ux0, uy0 - p->scroll_y, ux1, uy1 - p->scroll_y);
    }

    // Logs are closed: the first three times one by one, and then one by 64 (the old"one by one"brushes thousands of lines on the timer page).
    // It's the only evidence of how much was saved by the partial redraw.
    // 日志收敛：前 3 次逐条打，之后每 64 次一条（旧的"每次一行"在定时器页面上会刷到几千行）。
    // 行里带上"变了几个盒子 / 脏区多大"，这也是局部重绘到底省了多少的唯一证据。
    ++p->rebuild_count;
    if(p->rebuild_count <= 3 || (p->rebuild_count % 64) == 0)
    {
        std::fprintf(stderr, "[page] DOM 重建 #%d：变化 %d / 新增 %d / 删除 %d 个盒子，脏区 %d,%d %dx%d%s\n",
                     p->rebuild_count, changed, added, removed, ux0, uy0 - p->scroll_y, w, h,
                     full ? "（退回整屏）" : "");
    }
    return 1;
}

extern "C" {

// Stage 10 element-level scroll hooks are defined after rebuild_if_dirty (where they can be directly rebuilt),
// But page_create hang them in js_host earlier, so give the statement in the same link.
// 阶段10 的元素级滚动钩子定义在 rebuild_if_dirty 之后（那里才能直接调重建），
// 但 page_create 更早就把它们挂进 js_host，所以先在同一个链接段里给声明。
static int  host_elem_scroll(void *user, lxb_dom_node_t *node, int horizontal);
static void host_set_elem_scroll(void *user, lxb_dom_node_t *node, int horizontal, int value);
// Element geometry hook homogeneity for Phase 11 (page_create to hang js_host)
// 阶段11 的元素几何钩子同理（page_create 里要挂进 js_host）
static int  host_elem_metric(void *user, lxb_dom_node_t *node, int which);
static lxb_dom_node_t *host_offset_parent(void *user, lxb_dom_node_t *node);
// Stage 17 VII: hit by the point of view (document.elementFromPoint)
// 阶段17 第七片：按视口坐标命中（document.elementFromPoint）
static lxb_dom_node_t *host_hit_test(void *user, int x, int y);
static int            host_caret_at_x(void *user, lxb_dom_node_t *node, int x, int *byte_offset);
// Phase 17: 10: host realization of Get ComputedStyle (only exposed litehtml css_properties real fields)
// 阶段17 第十片：getComputedStyle 的宿主实现（只暴露 litehtml css_properties 真有的字段）
static int            host_computed_style(void *user, lxb_dom_node_t *node, const char *prop, char *buf, int cap);
// Stage 12, focus hook for the second piece.
// 阶段12 第二片的焦点钩子（同样要挂进 js_host）
static lxb_dom_node_t *host_get_focus(void *user);
static size_t           host_get_value(void *user, lxb_dom_node_t *node, char *out, int cap);
static void             host_set_value(void *user, lxb_dom_node_t *node, const char *text);
static int              host_get_caret(void *user, lxb_dom_node_t *node);
static void             host_set_caret(void *user, lxb_dom_node_t *node, int caret);
// Phase 16, the second selection hook.
// 阶段16 第二片的选区钩子（同样要挂进 js_host）
static int              host_get_sel(void *user, lxb_dom_node_t *node, int *start, int *end);
static void             host_set_sel(void *user, lxb_dom_node_t *node, int start, int end);
static int             host_set_focus(void *user, lxb_dom_node_t *node);
// Stage 16: Click two little tools in your life. page_mouse_down Before they appeared,
// So first you state (definition edits that section in the input box, and edit_caret_rect same paragraph).
// 阶段16 第二片：点击命中的两个小工具。page_mouse_down 在文件里出现得比它们早，
// 所以先声明（定义在输入框编辑那一节，和 edit_caret_rect 同段）。
static lxb_dom_node_t *input_ancestor(lxb_dom_node_t *n);
static int             edit_byte_at_x(page *p, lxb_dom_node_t *node, int doc_x);
static void            dirty_edit_box(page *p);
static int             page_focus_set(page *p, lxb_dom_node_t *node);
// Canvas canvas (page_create to hang in stage 14 js_host
// 阶段14 的 canvas 脏区钩子（page_create 里要挂进 js_host）
static void            host_invalidate_node(void *user, lxb_dom_node_t *node);
// Phase 15: document.title → Window Title (also to insert js_host in page_create)
// 阶段15：document.title → 窗口标题（同样要在 page_create 里挂进 js_host）
static void            host_set_title(void *user, const char *text);
// Stage 34: Cross-document navigation / reload the record of intent (also to be mounted in page_create js_host)
// 阶段34：跨文档导航 / 重载的意图记录（也要在 page_create 里挂进 js_host）
static int             host_request_navigation(void *user, const char *url, int replace);
static int             host_request_reload(void *user);
static int             host_request_history_go(void *user, int delta);
static int             host_history_length(void *user);
// Phase 36: `<a target="_blank">` New label intent
// 阶段36：`<a target="_blank">` 的新标签意图
static int             host_request_new_tab(void *user, const char *url);

// Debug switch: WEBGLANCE_FORCE_FALLBACK = 1 Forced to take the path of"Lexbor parsing failed back gumbo".
// There is only one reason for this: the downgraded tip (R18) can hardly be triggered in the real environment and there is a way to verify it.
// This environmental variable is not set for production use.
// 调试开关：WEBGLANCE_FORCE_FALLBACK=1 时强制走"Lexbor 解析失败 → 回退 gumbo"这条路径。
// 存在的理由只有一个——降级提示条（R18）在真实环境里几乎触发不到，得有办法验证它。
// 生产使用不要设这个环境变量。
static bool force_fallback()
{
    const char *v = std::getenv("WEBGLANCE_FORCE_FALLBACK");
    return v && v[0] && v[0] != '0';
}

// Phase 13 First: localStorage bytes entry and exit. The page level only knows"Road + Buffer",
// The location of the file is in storage_win.cpp (windows.h not the same symbol as lithtml),
// Sequenced format in js_dom.cpp. Each of the three floors has one layer, and none of the other floors will be touched.
// 阶段13 第一片：localStorage 的字节出入口。页面层只知道""路径 + 缓冲""，
// 文件位置与读写细节在 storage_win.cpp（windows.h 与 litehtml 有同名符号，不能同 TU），
// 序列化格式在 js_dom.cpp。三层各管一段，谁换实现都不牵动另外两层。
static size_t host_storage_read(void *user, char *out, int cap)
{
    page *p = static_cast<page *>(user);
    if(!p || p->storage_path.empty()) return 0;
    return (size_t) mini_ele_storage_load(p->storage_path.c_str(), out, cap);
}

static int host_storage_write(void *user, const char *text, int len)
{
    page *p = static_cast<page *>(user);
    if(!p || p->storage_path.empty()) return 0;
    return mini_ele_storage_save(p->storage_path.c_str(), text, len);
}

// Stage 13, three raw materials for the `storage` event.
// (a) Data is the direct path to the library file (the same.dat = the same library); stamp is the"substitute"of the document;
// Url is the document URL (this project is in the form of a folder of the page).
// 阶段13 第三片：`storage` 事件的三件原料。
// identity 直接给库文件路径（同一个 .dat = 同一个库）；stamp 是文件的"代"；
// url 是文档 URL（本工程按"页面所在目录"拼成 file:/// 形式）。
static size_t host_storage_ident(void *user, char *out, int cap)
{
    page *p = static_cast<page *>(user);
    if(!p || p->storage_path.empty() || !out || cap <= 0) return 0;
    size_t n = p->storage_path.size();
    if(n >= (size_t) cap) n = (size_t) cap - 1;
    std::memcpy(out, p->storage_path.c_str(), n);
    out[n] = '\0';
    return n;
}

static long long host_storage_stamp(void *user)
{
    page *p = static_cast<page *>(user);
    if(!p || p->storage_path.empty()) return 0;
    return mini_ele_storage_stamp(p->storage_path.c_str());
}

static size_t host_page_url(void *user, char *out, int cap)
{
    page *p = static_cast<page *>(user);
    if(!p || !out || cap <= 0) return 0;
    size_t n = p->page_url.size();
    if(n >= (size_t) cap) n = (size_t) cap - 1;
    std::memcpy(out, p->page_url.c_str(), n);
    out[n] = '\0';
    return n;
}

// Phase 29: location.href with** document** URL. No document_url return directory URL,
// Maintains the behavior prior to phase 26 (no file path exists on a pure interconnection page).
// 阶段29：location.href 用**文档** URL。没有 document_url 时退回目录 URL，
// 保持阶段26 之前的行为不变（纯内联页面本来就没有文件路径）。
static size_t host_document_url(void *user, char *out, int cap)
{
    page *p = static_cast<page *>(user);
    if(!p || !out || cap <= 0) return 0;
    const std::string &u = p->document_url.empty() ? p->page_url : p->document_url;
    size_t n = u.size();
    if(n >= (size_t) cap) n = (size_t) cap - 1;
    std::memcpy(out, u.c_str(), n);
    out[n] = '\0';
    return n;
}

// Phase 49: main side of the bridge in frame JS. The frame tree is only found on the page layer, the layer press id for the direct frame;
// Embedded frames are transmitted from their respective parent pages, not across the layers to avoid a id being misunderstood throughout the tree.
// 阶段49：iframe JS 桥的宿主侧。帧树只在页面层，JS 层按 id 找直接子帧；
// 嵌套帧由各自的父页转发，跨层不遍历，避免一个 id 在整棵树里被误解。
static embedded_frame *frame_by_id(page *p, const char *id)
{
    if(!p || !id || !id[0]) return nullptr;
    for(auto &f : p->frames)
        if(f->id == id) return f.get();
    return nullptr;
}

static int host_frame_count(void *user)
{
    page *p = static_cast<page *>(user);
    return p ? (int) p->frames.size() : 0;
}

static int host_frame_id_at(void *user, int index, char *out, int cap)
{
    page *p = static_cast<page *>(user);
    if(!p || !out || cap <= 0 || index < 0 || index >= (int) p->frames.size()) return 0;
    std::snprintf(out, (size_t) cap, "%s", p->frames[(size_t) index]->id.c_str());
    return 1;
}

static int host_frame_id_for_node(void *user, lxb_dom_node_t *node, char *out, int cap)
{
    page *p = static_cast<page *>(user);
    if(!p || !node || !out || cap <= 0) return 0;
    for(auto &f : p->frames)
        if(f->node == node)
        {
            std::snprintf(out, (size_t) cap, "%s", f->id.c_str());
            return 1;
        }
    return 0;
}

static int host_frame_same_origin(void *user, const char *frame_id)
{
    page *p = static_cast<page *>(user);
    embedded_frame *f = frame_by_id(p, frame_id);
    if(!f || !f->child) return 0;
    // Sandbox is not allow-same-origin: either URL is separated by opaque origin.
    // sandbox 未 allow-same-origin：不管 URL 是否相同都按 opaque origin 隔离。
    if(f->opaque_origin || f->child->opaque_origin) return 0;
    if(getenv("WEBGLANCE_DIAG"))
        std::fprintf(stderr, "[diag] frame same-origin %s parent=[%s] child=[%s]\n", frame_id,
                     p->origin.c_str(), f->child->origin.c_str());
    return f->child->origin == p->origin ? 1 : 0;
}

static const char *host_document_origin(void *user)
{
    page *p = static_cast<page *>(user);
    return p && !p->origin.empty() ? p->origin.c_str() : "null";
}

static int host_frame_eval(void *user, const char *frame_id, const char *code, char *out, int out_cap,
                           char *err, int err_cap)
{
    page *p = static_cast<page *>(user);
    embedded_frame *f = frame_by_id(p, frame_id);
    if(!f || !f->child || !f->child->js || !code) return 0;

    if(out && out_cap > 0) out[0] = '\0';
    if(err && err_cap > 0) err[0] = '\0';
    bool ok = mini_ele::js_eval_global_capture(f->child->js, code, std::strlen(code), "iframe-eval", out, out_cap,
                                               err, err_cap);
    return ok ? 1 : 0;
}

static int host_frame_post(void *user, const char *frame_id, const char *json, const char *target_origin)
{
    page *p = static_cast<page *>(user);
    embedded_frame *f = frame_by_id(p, frame_id);
    if(!p || !f || !f->child || !json) return 0;
    if(target_origin && target_origin[0] && std::strcmp(target_origin, "*") != 0 &&
       f->child->origin != target_origin)
        return 0;

    frame_message m;
    m.json      = json;
    m.origin    = p->origin;
    m.source_id = p->frame_id;
    f->child->inbox.push_back(std::move(m));
    return 1;
}

static int host_parent_post(void *user, const char *json, const char *target_origin)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->parent_page || !json) return 0;
    if(target_origin && target_origin[0] && std::strcmp(target_origin, "*") != 0 &&
       p->parent_page->origin != target_origin)
        return 0;

    frame_message m;
    m.json      = json;
    m.origin    = p->origin;
    m.source_id = p->frame_id;
    p->parent_page->inbox.push_back(std::move(m));
    return 1;
}

static int host_parent_set(void *user, const char *name, const char *json)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->parent_page || !p->js || !name || !json) return 0;

    std::string callback_id;
    if(json[0] == '{')
    {
        const char* marker = std::strstr(json, "\"__wgCallback\":\"");
        if(marker)
        {
            marker += std::strlen("\"__wgCallback\":\"");
            const char* end = std::strchr(marker, '"');
            if(end) callback_id.assign(marker, (size_t) (end - marker));
        }
    }

    auto js_quote = [](const std::string& value) {
        std::string out;
        out.reserve(value.size() + 8);
        for(char c : value)
        {
            if(c == '\\' || c == '"') out.push_back('\\');
            out.push_back(c);
        }
        return out;
    };
    std::string escaped_name = js_quote(name);
    std::string escaped_id = js_quote(callback_id);

    std::string code;
    if(!callback_id.empty())
    {
        code = "(function(){var n=" + std::string("\"") + escaped_name + "\";"
               "globalThis[n]=function(){if(n==='addListener'&&arguments.length>=2&&"
               "arguments[0]&&typeof arguments[0].addEventListener==='function'){"
               "arguments[0].addEventListener('x',arguments[1]);return;} "
               "if(!globalThis.__wgFrameActive||"
               "globalThis.__wgFrameActive[" + std::string("\"") + p->frame_id +
               "\"]!==true)return;return __wgFrameEval(" +
               std::string("\"") + p->frame_id + "\""
               ",'(function(){var v=window.__wgParentCallbacks[" +
               std::string("\"") + escaped_id + "\"];"
               "if(typeof v===\\\"function\\\")return v.apply(null,arguments);"
               "if(v&&typeof v.handleEvent===\\\"function\\\")return v.handleEvent.apply(v,arguments);})()');};})()";
    }
    else
    {
        std::string escaped_json = js_quote(json);
        code = "(function(){try{globalThis[" + std::string("\"") + escaped_name +
               "\"]=JSON.parse(" + std::string("\"") + escaped_json +
               "\")}catch(e){globalThis[" + std::string("\"") + escaped_name +
               "\"]=" + std::string("null") + "}})()";
    }
    char out[64] = {0};
    char err[256] = {0};
    return mini_ele::js_eval_global_capture(p->parent_page->js, code.c_str(), code.size(),
                                            "parent-set", out, (int) sizeof out,
                                            err, (int) sizeof err) ? 1 : 0;
}

static int host_self_id(void *user, char *out, int cap)
{
    page *p = static_cast<page *>(user);
    if(!p || !out || cap <= 0) return 0;
    std::snprintf(out, (size_t) cap, "%s", p->frame_id.c_str());
    return p->frame_id.empty() ? 0 : 1;
}

static int host_has_parent(void *user)
{
    page *p = static_cast<page *>(user);
    return (p && p->parent_page) ? 1 : 0;
}

// Stage 50: The corresponding action is refused when the Sandbox does not write allow-popups (or allow-modals).
// Non-sandbox pages are all allowed.
// 阶段50：sandbox 没写 allow-popups（或没写 allow-modals）时，对应动作直接拒绝。
// 非 sandbox 页面一律允许。
static int host_allow_popups(void *user)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->sandbox_present) return 1;
    return (p->sandbox_flags & kSandboxPopups) ? 1 : 0;
}

// Stage 13, second piece: bytes exit and exit of the Fetch."This is not http(s)"on the page level.
// Real requests and files are both net_win.cpp (windows.h / winhttp.h not allowed into this TU, see R39).
// **Sync**: Calling its script will block the response back or overtime - the no-line is the R12 trade-off.
// 阶段13 第二片：fetch 的取字节出入口。页面层只判断"这是不是 http(s)"，
// 真正的请求与文件读取都在 net_win.cpp（windows.h / winhttp.h 不能进这个 TU，见 R39）。
// **同步**：调用它的脚本会阻塞到响应回来或超时——不开线程是 R12 的取舍。
static int host_net_fetch(void *user, const char *url, const char *method, const char *headers, const char *body,
                          int body_len, int timeout_ms, char **out_body, int *out_len, int *out_status,
                          char **out_headers, char *err, int errcap)
{
    page *p = static_cast<page *>(user);
    if(!p || !url || !url[0]) return -1;

    auto has_prefix = [](const char *s, const char *prefix) {
        size_t n = 0;
        while(prefix[n]) n++;
        for(size_t i = 0; i < n; ++i)
        {
            char c = s[i];
            if(c >= 0 && c < 0x20) return false;
            if(c >= (char)0x41 && c <= (char)0x5A) c = (char) (c - 0x41 + 0x61);
            if(c != prefix[i]) return false;
        }
        return true;
    };

    // Stage 17: --base-url resolves** site root path** ("/login") to absolute
    // Http(s). The page's own relative resource ("platform- config.json") is still taken by the file:/// page directory, and the page's own resource is still available.
    // Otherwise, the read configuration will be sent to the API service by error when the login page starts.
    // 阶段17 第二十九片：--base-url 时把**站点根路径**（"/login" 这种）解析成绝对
    // http(s)。页面自己的相对资源（"platform-config.json"）仍按 file:/// 页面目录取，
    // 否则登录页启动时读配置会被误发到 API 服务。
    std::string resolved;
    const char *final_url = url;
    const char *base = (p->cont ? p->cont->base_dir.c_str() : "");
    if(!p->request_base.empty() && url[0] == '/' && url[1] != '/')
    {
        resolved = p->request_base + url;
        final_url = resolved.c_str();
    }
    else if(base && (base[0] == 'h' || base[0] == 'H') &&
            (has_prefix(base, "http://") || has_prefix(base, "https://")) &&
            !has_prefix(final_url, "http://") && !has_prefix(final_url, "https://"))
    {
        // Stage 37: HTTP Fetch("data.json") in a document to drop in the same directory as the document,
        // Not a local filesystem. Root path"/x"spelled back origin.
        // 阶段37：HTTP 文档里的 fetch("data.json") 要落在文档同目录，
        // 不是本地文件系统。根路径 "/x" 拼回 origin。
        if(url[0] == '/' && url[1] != '/')
        {
            size_t scheme = std::string(base).find("://");
            size_t slash  = (scheme == std::string::npos) ? std::string::npos
                                                          : std::string(base).find('/', scheme + 3);
            resolved = ((slash == std::string::npos) ? std::string(base) : std::string(base).substr(0, slash)) + url;
        }
        else if(url[0] != '/')
        {
            resolved = std::string(base) + "/" + url;
        }
        if(!resolved.empty()) final_url = resolved.c_str();
    }

    if(has_prefix(final_url, "http://") || has_prefix(final_url, "https://"))
        return mini_ele_http_request(final_url, method, headers, body, body_len, timeout_ms, out_body, out_len,
                                     out_status, out_headers, nullptr, err, errcap);

    return mini_ele_file_request(base, url, out_body, out_len, out_status, out_headers, err, errcap);
}

static void host_net_free(void *user, char *p_bytes)
{
    (void) user;
    mini_ele_bytes_free(p_bytes);
}

page_t *page_create(const char *html, int width, int height, const page_options *opts)
{
    return page_create_internal(html, width, height, opts, nullptr, nullptr, 0);
}

static page *page_create_internal(const char *html, int width, int height, const page_options *opts,
                                  page *parent, const char *frame_id, int frame_depth)
{
    if(!html)
    {
        std::fprintf(stderr, "[page] html 为空\n");
        return nullptr;
    }
    if(width <= 0) width = 800;
    if(height <= 0) height = 600;

    page *p = new page();
    p->parent_page = parent;
    p->frame_depth = frame_depth;
    if(frame_id) p->frame_id = frame_id;
    p->cont = new olive_container();
    p->width  = width;
    p->height = height;
    p->cont->viewport_w = width;
    p->cont->viewport_h = height;

    // Phase 6: Remove the title first (window title, not related to the solver)
    // 阶段6：先把标题取出来（窗口标题要它，与解析器无关）
    extract_title(html, p->title, sizeof p->title);

    if(opts)
    {
        if(opts->font_path) p->cont->font_path = opts->font_path;
        if(opts->font_family) p->cont->font_family = opts->font_family;
        if(opts->base_dir) p->cont->base_dir = opts->base_dir;
        if(opts->default_font_size > 0) p->cont->default_font_size = opts->default_font_size;
        if(opts->background != 0) p->background = opts->background;
        if(opts->initial_hash) p->initial_hash = opts->initial_hash;
        if(opts->doc_history_len > 0) p->doc_history_len = opts->doc_history_len;
        p->sandbox_present = opts->sandbox_present ? 1 : 0;
        p->sandbox_flags   = opts->sandbox_flags;
    }
    // Scripts are checked for image sizes (img.naturalWidth) before execution, so the active pages are registered after the option has landed.
    // 脚本执行前就要能查图片尺寸（img.naturalWidth），所以活动页在选项落地后就登记。
    g_active_page = p;

    // Phase 13 First: LocalStorage route. By base_dir hash = > a library of pages in the same directory;
    // No base_dir can also be used (harrow empties), except for all"not given to directory"pages sharing a library.
    // 阶段13 第一片：localStorage 的落盘路径。按 base_dir 散列 => 同一目录的页面共用一个库；
    // 没有 base_dir 也能用（散列空串），只是所有"没给目录"的页面共用一条库。
    {
        char path_buf[512] = {0};
        if(mini_ele_storage_path(opts ? opts->base_dir : nullptr, path_buf, (int) sizeof path_buf))
            p->storage_path = path_buf;
        else
            std::fprintf(stderr, "[storage] 算不出库路径，本页 localStorage 不可用\n");
    }

    // Stage 13, three: url field of the storage event = document URL. This project page has no real URL,
    // Spelling a file:/// form with the"page's directory"; it's the same as the url page of the directory and the same calibre as the browser.
    // Phase 26 First: complete the directory ** absolute path ** and then spell. Run under bild--.\tests\ x.html
    // 时 base_dir 是相对路径，location.href 会变成 "file:///../tests/"——锚点解析出来的
    // The address is also"..."and the network panel is an unreadable URL. After completing the absolute path
    // location.href = "file:///C:/Users/…/tests/"，与浏览器口径一致。
    // 阶段13 第三片：storage 事件的 url 字段 = 文档 URL。本工程页面没有真 URL，
    // 用"页面所在目录"拼一个 file:/// 形式；同目录的页面 url 相同，和浏览器的口径一致。
    // 阶段26 第一片：目录先补成**绝对路径**再拼。跑在 build\ 下用 --html ..\tests\x.html
    // 时 base_dir 是相对路径，location.href 会变成 "file:///../tests/"——锚点解析出来的
    // 地址也带 ".."，network 面板里就是一条看不懂的 URL。补成绝对路径后
    // location.href = "file:///C:/Users/…/tests/"，与浏览器口径一致。
    if(opts && opts->base_dir && opts->base_dir[0])
    {
        std::string d = opts->base_dir;
        for(size_t i = 0; i < d.size(); i++)
            if(d[i] == '\\') d[i] = '/';
        bool absolute = !d.empty() && (d[0] == '/' || d[0] == '\\' ||
                                       (d.size() >= 2 && std::isalpha((unsigned char) d[0]) && d[1] == ':'));
        const bool http_base = d.compare(0, 7, "http://") == 0 || d.compare(0, 8, "https://") == 0;
        if(!absolute && !http_base)
        {
            char full[2048] = {0};
            if(_fullpath(full, opts->base_dir, (int) sizeof full) != nullptr)
            {
                d = full;
                for(size_t i = 0; i < d.size(); i++)
                    if(d[i] == '\\') d[i] = '/';
            }
        }
        while(!d.empty() && d.back() == '/') d.pop_back();
        // Stage 37: HTTP Document page_url is itself a web directory and can no longer be layered file:///。
        // Local files are still of the same calibre: file:///C:/dir/。
        // 阶段37：HTTP 文档的 page_url 本身就是网络目录，不能再套一层 file:///。
        // 本地文档仍按老口径：file:///C:/dir/。
        p->page_url = http_base ? (d + "/") : ("file:///" + d + "/");
        // Stage 29: Document URL (base_dir ** filenames** are partly transmitted by main).
        // Only absolute file:/// or http(s) will be accepted, and other writings will not be used before location.href becomes a string.
        // 阶段29：文档 URL（base_dir 的**文件名**部分由 main 传进来）。
        // 只接受绝对 file:/// 或 http(s)，别的写法宁可不用，免得 location.href 变成怪串。
        if(opts->document_url && opts->document_url[0])
        {
            std::string u = opts->document_url;
            if(u.compare(0, 8, "file:///") == 0 || u.compare(0, 7, "http://") == 0 ||
           u.compare(0, 8, "https://") == 0 || u.compare(0, 6, "about:") == 0 ||
           u.compare(0, 5, "blob:") == 0 || u.compare(0, 11, "javascript:") == 0)
                p->document_url = u;
        }
    }
    // Phase 17 Film XXIX: Request baseline (-base-url). Remove the tail slash and fix it when you're sorted.
    // 阶段17 第二十九片：请求基准（--base-url）。去掉尾斜杠，解析时统一补。
    if(opts && opts->request_base && opts->request_base[0])
    {
        p->request_base = opts->request_base;
        while(!p->request_base.empty() && p->request_base.back() == '/') p->request_base.pop_back();
        std::fprintf(stderr, "[net] 请求基准 = %s\n", p->request_base.c_str());
    }

    // Stage 49: Origin is set before running scripts. iframe.contentDocument Congenital judgement,
    // PostMessesage's targetOrigin relies on it; it is not recalculated every time it is accessed.
    // 阶段49：origin 在跑脚本前就定下来。iframe.contentDocument 的同源判断、
    // postMessage 的 targetOrigin 都靠它；不在每次取用时重新猜。
    {
        std::string doc_url = !p->document_url.empty() ? p->document_url : p->page_url;
        p->origin = url_origin(doc_url);
        if(p->origin.empty() && parent)
            // Srcdoc / about: blank inheritance father
            // srcdoc / about:blank 继承父 origin
            p->origin = parent->origin;
        // Phase 50: Opaque Sandbox defines origin as"null",
        // Otherwise, postmessage/ window.open in the first screen will be released by real origin.
        // 阶段50：opaque sandbox 在脚本执行前就把 origin 定成 "null"，
        // 否则首屏 <script> 里的 postMessage/window.open 会按真实 origin 放行。
        if(p->sandbox_present && !(p->sandbox_flags & kSandboxSameOrigin))
        {
            p->opaque_origin = 1;
            p->origin        = "null";
        }
    }

    // Compatible: Layout containers for background templates such as Element Plus / Pure-admin rely on browser flex
    // "Continue high"behavior. Upstream litehtml folds the box to zero on the percentage height + column to flex.
    // The content area is crushed into a narrow band and the menu entry is not drawn. This is only a subset of ** explicitly supported**
    // (Element Plus backstage page) Do a blockback, do not change the third-party source code and do not affect ordinary sites.
    // 兼容档：Element Plus / pure-admin 这类后台模板的布局容器依赖浏览器 flex 的
    // "内容撑高"行为，上游 litehtml 在百分比高度 + 列向 flex 上会把盒折叠成 0，
    // 导致内容区被压成一条窄带、菜单项不进绘制。这里只对**明确支持的子集**
    // （Element Plus 后台页）做块级兜底，不改第三方源码，也不影响普通站点。
    std::string compat_html_storage;
    const char *compat_html = html;
    if(html && std::strstr(html, "</head>"))
    {
        static const char kCompatCss[] =
            ".el-scrollbar__wrap,.el-scrollbar__view{display:block!important;height:100%!important}"
            ".outer-most{display:block!important}"
            // Stage 17: El-Card of Element Plus is display: flex + column.
            // Upstream litehtml does not calculate automatic height for this combination. Cards and body are both zero high, full page content.
            // Just header's line. Clear support is given to downgrade the card to a block level in the subset (without prejudice to other components of the card).
            // 阶段17 第三十五片：Element Plus 的 el-card 是 display:flex + column，
            // 上游 litehtml 对这个组合算不出自动高度，卡片和 body 都是 0 高，整页内容
            // 只剩 header 一行。明确支持子集里把卡片降级成块级（不影响卡片内其他组件）。
            ".el-card{display:block!important}"
            ".el-card__body{display:block!important;height:auto!important}"
            // The input/drop-down frame for Element Plus is innet box-shadow, litehtml without innet
            // The shadow, the control will become a white piece without a frame. 1px solid line border.
            // Element Plus 的输入框/下拉框边框是 inset box-shadow，litehtml 不画 inset
            // 阴影，控件会变成"没框的白块"。子集里换成等价 1px 实线边框。
            ".el-input__wrapper,.el-select__wrapper,.el-textarea__inner{"
            "box-shadow:none!important;border:1px solid #dcdfe6!important}"
            // The bullet window mask for Element Plus Plus Left/right:0, upstream litehtml for fixed
            // Right/bottom does not stretch and calculates the starting block to a static parent (actually 244,551),
            // The bullet window was pushed out of sight. Clearly supports changing the subset to absolute anchor to page origin + wide view.
            // Element Plus 的弹窗遮罩是 fixed + left/right:0，上游 litehtml 对 fixed 的
            // right/bottom 不撑宽，且把 containing block 原点算到静态父级（实测 244,551），
            // 弹窗被推到视口外。明确支持子集里改成 absolute 锚到页面原点 + 视口宽高。
            ".el-overlay,.el-overlay-dialog{position:absolute!important;left:0!important;top:0!important;"
            "width:100%!important;height:100%!important}";
        p->internal_head_styles = kCompatCss;
        compat_html_storage = std::string(html);
        size_t at = compat_html_storage.find("</head>");
        compat_html_storage.insert(at, std::string("<style id=\"miniele-compat\">") + kCompatCss + "</style>");
        compat_html = compat_html_storage.c_str();
    }

    try
    {
        if(opts && opts->parser == 1)
        {
            // Stage 2/3: DOM provided by Lexbor, litehtml only for layout and drawing
            // 阶段2/3：DOM 由 Lexbor 提供，litehtml 只做布局与绘制
            p->lex = force_fallback() ? nullptr : mini_ele::lexbor_parse(html);
            if(p->lex)
            {
                // Phase 47: <link integrity> Recheck
                // 阶段47：<link integrity> 反查
                p->cont->lex_doc = p->lex;
                // Stage 12, three: The opening value of `<input value="abc">` is to become a sub-node of its text in order to be typed.
                // It's a step before it's made, and it's worth it for the first time. It doesn't have to wait.
                // 阶段12 第三片：`<input value="abc">` 的初值要变成它的文本子节点才能被排版。
                // 这一步在建树之前做，第一次画出来就有值，不需要等焦点。
                mini_ele::lexbor_init_input_values(mini_ele::lexbor_document_node(p->lex));
                p->doc = mini_ele::lexbor_build_document(p->lex, p->cont, litehtml::master_css, {}, &p->map,
                                                          p->cont->base_dir, p->internal_head_styles);
                if(p->doc)
                {
                    std::fprintf(stderr, "[page] 解析器 = Lexbor（阶段3/4），litehtml 只做布局与绘制\n");
                }
            } else
            {
                // It is deliberate to retreat: the bridge is a problem that must be painted, otherwise it is impossible to judge whether the problem lies on the bridge or whether it is rendered.
                // However, the downgrade is visible (R18): scripts and events are not available on this path, and the top of the picture is a hint.
                // 回退是刻意的：桥接层出问题时必须还能画出东西，否则无法判断问题出在桥接还是渲染。
                // 但降级要可见（R18）：脚本与事件在这条路径上不可用，画面顶部画提示条。
                std::fprintf(stderr, "[page] Lexbor 解析失败，回退到内置 gumbo 解析器（脚本与事件不可用）\n");
                p->doc      = document::createFromString(estring(compat_html), p->cont);
                p->degraded = 1;
            }
        } else
        {
            p->doc = document::createFromString(estring(compat_html), p->cont);
            std::fprintf(stderr, "[page] 解析器 = gumbo（litehtml 内置）；gumbo 路径没有可变 DOM，不执行脚本\n");
        }
    } catch(const std::exception &e)
    {
        std::fprintf(stderr, "[page] HTML 解析异常：%s\n", e.what());
        delete p->cont;
        delete p;
        return nullptr;
    }

    if(!p->doc)
    {
        std::fprintf(stderr, "[page] HTML 解析失败\n");
        mini_ele::lexbor_free_document(p->lex);
        delete p->cont;
        delete p;
        return nullptr;
    }

    // Phase 49: Build the frame and then run the script. It's only in the parent script that you get something.
    // Subpage Script by page_create_internal Runs itself in the order of the document.
    // 阶段49：先建子帧，再跑父页脚本。父页脚本里的 iframe.contentWindow 才拿得到东西；
    // 子页脚本由子 page_create_internal 自己按文档顺序跑。
    if(p->lex)
    {
        g_active_page = p;
        load_iframes(p);
        g_active_page = p;
    }

    // Stage 3/4: Build JS engines (run with permanent page) and run internal connections <script>.
    // DOM The re-establishment of the entire re-establishment-litehtml tree is privately owned.
    // 阶段3/4：建 JS 引擎（运行时随页面常驻），跑内联 <script>。
    // DOM 改过就按改后的 DOM 整棵重建——litehtml 的重建渲染树入口是私有的。
    if(p->lex && !(opts && opts->disable_scripts))
    {
        // Stage 7/10: Scroll position to be returned to JS (page-wide scroll + element-level packagings rolling here)
        // 阶段7/10：把滚动位置以回调的形式交给 JS（整页滚动 + 元素级容器滚动都走这里）
        p->js_host.user            = p;
        p->js_host.scroll_y        = host_scroll_y;
        p->js_host.scroll_max      = host_scroll_max;
        p->js_host.set_scroll_y    = host_set_scroll_y;
        p->js_host.elem_scroll     = host_elem_scroll;
        p->js_host.set_elem_scroll = host_set_elem_scroll;
        p->js_host.elem_metric     = host_elem_metric;
        p->js_host.offset_parent   = host_offset_parent;
    p->js_host.hit_test        = host_hit_test;
    p->js_host.caret_at_x      = host_caret_at_x;
    p->js_host.computed_style  = host_computed_style;
        p->js_host.get_focus       = host_get_focus;
        p->js_host.set_focus       = host_set_focus;
        p->js_host.get_value       = host_get_value;
        p->js_host.set_value       = host_set_value;
        p->js_host.get_caret       = host_get_caret;
        p->js_host.set_caret       = host_set_caret;
        // Stage sixteen part two: text selection
        // 阶段16 第二片：选区
        p->js_host.get_sel         = host_get_sel;
        p->js_host.set_sel         = host_set_sel;
        p->js_host.storage_read    = host_storage_read;
        p->js_host.storage_write   = host_storage_write;
        // Stage 13, three: storage event
        // 阶段13 第三片：storage 事件
        p->js_host.storage_ident   = host_storage_ident;
        p->js_host.storage_stamp   = host_storage_stamp;
        p->js_host.page_url        = host_page_url;
    // Phase 29: location.href Use of documents URL
    // 阶段29：location.href 用文档 URL
    p->js_host.document_url    = host_document_url;
    p->js_host.document_origin = host_document_origin;
    // Stage thirteen part two: fetch requests
    // 阶段13 第二片：fetch 请求
    p->js_host.net_fetch       = host_net_fetch;
    p->js_host.net_free        = host_net_free;
        // Stage 14: Canvas local dirty area
        // 阶段14：canvas 局部脏区
        p->js_host.invalidate_node = host_invalidate_node;
        // Phase 15: document.title Window Title
        // 阶段15：document.title → 窗口标题
        p->js_host.set_title       = host_set_title;
        // Stage 34: Cross-document navigation, main cycle
        // 阶段34：跨文档导航 → 主循环
        p->js_host.request_navigation = host_request_navigation;
        p->js_host.request_reload     = host_request_reload;
        // Phase 35: Cross-document back/forward
        // 阶段35：跨文档 back/forward
        p->js_host.request_history_go = host_request_history_go;
        p->js_host.history_length     = host_history_length;
        // Phase 36: target = blank new label
        // 阶段36：target=_blank 新标签
        p->js_host.request_new_tab    = host_request_new_tab;
        // Stage forty-nine: the iframe JS bridge
        // 阶段49：iframe 的 JS 桥
        p->js_host.frame_count       = host_frame_count;
        p->js_host.frame_id_at       = host_frame_id_at;
        p->js_host.frame_id_for_node = host_frame_id_for_node;
        p->js_host.frame_same_origin = host_frame_same_origin;
        p->js_host.frame_eval        = host_frame_eval;
        p->js_host.frame_post        = host_frame_post;
        p->js_host.parent_post       = host_parent_post;
        p->js_host.parent_set        = host_parent_set;
        p->js_host.self_id           = host_self_id;
        p->js_host.has_parent        = host_has_parent;
        p->js_host.allow_popups      = host_allow_popups;

        p->js = mini_ele::js_engine_create(p->lex, width, height, &p->js_host);
        // Phase 34: <a> Click to transfer to JS Layer
        // 阶段34：<a> 点击转给 JS 层
        if(p->cont) p->cont->js = p->js;
        if(p->js && !p->initial_hash.empty())
            mini_ele::js_engine_set_initial_hash(p->js, p->initial_hash.c_str());

        // Stage 11: Intraconnected scripts are also read in layout (the layout in the browser is JS simultaneous visible, reading the clit Height has immediate value).
        // The shell was originally"Script first, last"render, so all the geometry in the script was 0-- geometry.
        // Tired by this sequence. So the script is first rendered once; the cost is to open the file more than once (one time, not every frame).
        // 阶段11：内联脚本也要读得到布局（浏览器里布局对 JS 是同步可见的，读 clientHeight 立即有值）。
        // 本外壳原本是"脚本先跑、最后才 render"，于是脚本里读到的几何全是 0——几何 API 一上线就会
        // 被这个顺序绊住。所以脚本这棵树先 render 一次；代价是打开文件多一次布局（一次性，非每帧）。
        if(p->doc) p->doc->render((pixel_t) width, render_all);

        bool dirty = p->js ? mini_ele::js_run_document_scripts(p->js) : false;
        if(dirty)
        {
            document::ptr rebuilt =
                mini_ele::lexbor_build_document(p->lex, p->cont, litehtml::master_css, {}, &p->map,
                                                p->cont->base_dir, p->internal_head_styles);
            if(rebuilt)
            {
                p->doc = rebuilt;
                std::fprintf(stderr, "[page] JS 改过 DOM，已按新 DOM 重建渲染树\n");
            } else
            {
                std::fprintf(stderr, "[page] JS 改过 DOM 但重建失败，保留脚本执行前的渲染树\n");
            }
        }
        // The dirty tags of the initial script are consumed here. Don't let the first mouse move again.
        // 初始脚本的脏标记在这里消费掉，别让第一次鼠标移动白重建一次
        mini_ele::js_take_dirty(p->js);
        if(dirty) sync_iframes(p);
    }

    // Lthtml has to be render() before draw(), or the coordinates of all boxes are 0
    // litehtml 必须 render() 之后才能 draw()，否则所有盒子的坐标都是 0
    p->doc->render((pixel_t) width, render_all);
    // Phase 8: First reconstruction will follow this pattern. That's right.
    // 阶段8：第一次重建要跟这份布局比
    snap_take(p);
    g_active_page = p;
    return p;
}

void page_destroy(page_t *p)
{
    page_destroy_internal(p);
}

static void page_destroy_internal(page *p)
{
    if(!p) return;
    const bool diag = getenv("WEBGLANCE_DIAG") != nullptr;
    if(diag) { std::fprintf(stderr, "[destroy] begin %p depth=%d\n", (void *) p, p->frame_depth); std::fflush(stderr); }
    if(g_active_page == p) g_active_page = nullptr;
    // Phase 49: Destroy the frame first. The child page's parent_page is a nudity pointer, and it works when the father page is alive.
    // 阶段49：先销毁子帧。子 page 的 parent_page 是裸指针，父 page 还活着时它才有效。
    destroy_frames(p);
    if(diag) { std::fprintf(stderr, "[destroy] frames done %p\n", (void *) p); std::fflush(stderr); }
    // Order: First put JS (functional objects in the listener point to context), then put the document and DOM
    // 顺序要紧：先放 JS（监听器里的函数对象指向 context），再放文档与 DOM
    // It's done.
    // 里面已经顺手 canvas_forget_document（阶段14）
    mini_ele::js_engine_destroy(p->js);
    if(diag) { std::fprintf(stderr, "[destroy] js done %p\n", (void *) p); std::fflush(stderr); }
    // The canvas may have existed when it could not be built.
    // JS 建不起来（降级路径）时画布也可能存在过，这里再保险一次——按文档清是幂等的
    mini_ele::canvas_forget_document(p->lex);
    p->doc.reset();
    mini_ele::lexbor_free_document(p->lex);
    if(diag) { std::fprintf(stderr, "[destroy] doc done %p\n", (void *) p); std::fflush(stderr); }
    delete p->cont;
    if(diag) { std::fprintf(stderr, "[destroy] cont done %p\n", (void *) p); std::fflush(stderr); }
    delete p;
}

void page_set_viewport(page_t *p, int width, int height)
{
    if(!p || !p->doc) return;
    if(width <= 0 || height <= 0) return;
    p->width  = width;
    p->height = height;
    p->cont->viewport_w = width;
    p->cont->viewport_h = height;
    if(p->js) mini_ele::js_set_viewport(p->js, width, height);
    // Scroll positions may cross when the view is short.
    // 视口变矮时滚动位置可能越界，先夹住再布局
    int max_scroll = (int) p->doc->height() - height;
    if(max_scroll < 0) max_scroll = 0;
    if(p->scroll_y > max_scroll) p->scroll_y = max_scroll;
    p->cont->scroll_y = p->scroll_y;
    p->doc->render((pixel_t) width, render_all);
    // All coordinates changed after reordering, the whole screen was dirty; the snapshots were taken again, otherwise the next reconstruction would take the old geometry as the baseline.
    // 重排之后所有坐标都变了，整屏脏；快照也要重拍，否则下一次重建拿旧几何做基线
    dirty_all(p, "视口变化");
    snap_take(p);
    std::fprintf(stderr, "[page] 视口变化 %dx%d，按新宽度重排后文档高度 = %d px\n", width, height,
                 (int) p->doc->height());
}

/* ------------------------------ 阶段4：输入 ------------------------------ */

// Turn the litehtml hit element into Lexbor node; return the nullaptr if it is not available (point in blank)
// 把 litehtml 命中的元素翻成 Lexbor 节点；拿不到就返回 nullptr（点在空白处）
static lxb_dom_node_t *hit_node(page *p, int x, int y, const litehtml::element *el)
{
    if(!p || !p->doc) return nullptr;

    // Stage 17, 2nd : ** Hit yourself by coordinates **, no longer dependent only `get_over_element()`.
    // The latter will only be refreshed if it's true.
    // It might still be on the `body` -- the symptoms are"pointed on the button, mousedown reports target= BODY."
    // It's exactly the kind of litehtml himself in on_mouse_over : finding the deepest elements from the point where the roots are rendered.
    // The coordinates correspond to on_lbutton_down (the first y is the document coordinates and the second is the visual mouth coordinates).
    // 阶段17 第二片：**按坐标自己命中一次**，不再只依赖 `get_over_element()`。
    // 后者只有"真 hover"（MOTION）才会刷新；自动化里 `Warp` 出来的点击、脚本刚建出来的节点，
    // 它可能还停在 `body` 上——症状是"点在按钮上，mousedown 却报 target=BODY"。
    // 用的正是 litehtml 自己在 on_mouse_over 里那套：从渲染树根按点找最深元素。
    // 坐标口径与 on_lbutton_down 一致（第一个 y 是文档坐标，第二个是视口坐标）。
    std::shared_ptr<litehtml::element> by_point;
    if(std::shared_ptr<litehtml::render_item> root = p->doc->root_render())
    {
        by_point = root->get_element_by_point((pixel_t) x, (pixel_t) (y + p->scroll_y), (pixel_t) x,
                                              (pixel_t) y, nullptr);
    }

    const litehtml::element *pick = by_point ? by_point.get() : el;
    if(!pick) return nullptr;
    if(getenv("WEBGLANCE_DIAG"))
        fprintf(stderr, "[diag] HIT %s .%s @%d,%d\n", pick->get_tagName(),
                pick->get_attr("class"), x, y);
    return mini_ele::lexbor_node_for_element(p->map, pick);
}

// Stage 17 VII: `document.elementFromPoint(x, y)` Hosts achieve.
// The caliber is identical to hit_node (x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x x xxxxxxxxxxxxxxxxx xxxxxxxxxxxxxxxx xxxxxxxxx xxxxxxxxxxxxxxxxxxxxxxxxx) and xxxxxK)
// There's only one difference:** there's no el to back** — point back at the blank.
// 阶段17 第七片：`document.elementFromPoint(x, y)` 的宿主实现。
// 口径与 hit_node 完全一致（x 视口横坐标、y 视口纵坐标，内部自己加页面滚动），
// 区别只有一点：**没有 el 可以退**——点在空白处就交回 nullptr（浏览器给 null）。
static lxb_dom_node_t *host_hit_test(void *user, int x, int y)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->doc) return nullptr;
    std::shared_ptr<litehtml::render_item> root = p->doc->root_render();
    if(!root) return nullptr;
    std::shared_ptr<litehtml::element> at = root->get_element_by_point(
        (pixel_t) x, (pixel_t) (y + p->scroll_y), (pixel_t) x, (pixel_t) y, nullptr);
    if(!at) return nullptr;
    return mini_ele::lexbor_node_for_element(p->map, at.get());
}

// Phase 17 VIII: `caretPositionFromPoint` cross-coordinate bytes lower mark.
// Reuse click drop-point (`edit_byte_at_x` with the nearest border by each prefix width); not edit box given -1.
// 阶段17 第八片：`caretPositionFromPoint` 的横坐标 → 字节下标。
// 复用点击落点那套（`edit_byte_at_x`，按每个前缀宽度取最近边界）；不是编辑框给 -1。
static int host_caret_at_x(void *user, lxb_dom_node_t *node, int x, int *byte_offset)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->doc || !node || !byte_offset) return -1;
    int b = edit_byte_at_x(p, node, x);
    if(b < 0) return -1;
    *byte_offset = b;
    return 0;
}

// Stage 17 Tenth: `getComputedStyle` host realization.
// Only translate typehtml `css_properties` true fields (display / position / colour / font / line height / box model /
// Offset / Spill / Visibility / z-index/ Text Alignment. Unfilled Fields (font-family, font-water, opacity,
// Transform returns -1, JS layers to empty strings -** unassembled**, otherwise the assembly library holds a false value for branches that are worse than it gets.
// Length caliber: pixels after layout** (width/head) that can get render_item and the rest with a string css_length
// (possibly `0` / `10px` / `50%`, write ROADMAP boundary with the percentage difference of browser computer value).
// 阶段17 第十片：`getComputedStyle` 的宿主实现。
// 只翻译 litehtml `css_properties` 真有的字段（display / position / 颜色 / 字号 / 行高 / 盒模型 /
// 偏移 / 溢出 / 可见性 / z-index / 文本对齐）。没存的字段（font-family、font-weight、opacity、
// transform）一律返回 -1，JS 层给空串——**不编值**，否则组件库拿着假值做分支比拿不到更糟。
// 长度口径：能拿到 render_item 的用**布局后的像素**（width/height），其余用 css_length 的字符串
// （可能是 `0` / `10px` / `50%`，与浏览器 computed value 在百分比上的差异写进 ROADMAP 边界）。
static const char *computed_display_text(int v)
{
    switch(v)
    {
    case display_none: return "none";
    case display_block: return "block";
    case display_inline: return "inline";
    case display_inline_block: return "inline-block";
    case display_inline_table: return "inline-table";
    case display_list_item: return "list-item";
    case display_table: return "table";
    case display_table_caption: return "table-caption";
    case display_table_cell: return "table-cell";
    case display_table_column: return "table-column";
    case display_table_column_group: return "table-column-group";
    case display_table_footer_group: return "table-footer-group";
    case display_table_header_group: return "table-header-group";
    case display_table_row: return "table-row";
    case display_table_row_group: return "table-row-group";
    case display_inline_text: return "inline";
    case display_flex: return "flex";
    case display_inline_flex: return "inline-flex";
    case display_grid: return "grid";
    case display_inline_grid: return "inline-grid";
    case display_contents: return "contents";
    default: return "inline";
    }
}

static const char *computed_position_text(int v)
{
    switch(v)
    {
    case element_position_relative: return "relative";
    case element_position_absolute: return "absolute";
    case element_position_fixed: return "fixed";
    default: return "static";
    }
}

static const char *computed_visibility_text(int v)
{
    switch(v)
    {
    case visibility_hidden: return "hidden";
    case visibility_collapse: return "collapse";
    default: return "visible";
    }
}

static const char *computed_overflow_text(int v)
{
    switch(v)
    {
    case overflow_hidden: return "hidden";
    case overflow_scroll: return "scroll";
    case overflow_auto: return "auto";
    case overflow_no_display: return "hidden";
    case overflow_no_content: return "hidden";
    default: return "visible";
    }
}

static const char *computed_align_text(int v)
{
    switch(v)
    {
    case text_align_right: return "right";
    case text_align_center: return "center";
    case text_align_justify: return "justify";
    default: return "left";
    }
}

static void computed_color_text(const web_color &c, char *buf, int cap)
{
    if(c.alpha >= 255)
        std::snprintf(buf, (size_t) cap, "rgb(%u, %u, %u)", (unsigned) c.red, (unsigned) c.green,
                      (unsigned) c.blue);
    else
        std::snprintf(buf, (size_t) cap, "rgba(%u, %u, %u, %.3g)", (unsigned) c.red, (unsigned) c.green,
                      (unsigned) c.blue, (double) c.alpha / 255.0);
}

// Length →computed text. This debugging format,
// The browser caliber is `200px`, so you press `val()/units()` spelling (% to `50%`, predefined to `auto`).
// 长度 → computed 文本。litehtml 的 `to_string()` 给的是 "200.000000(px)" 这种调试格式，
// 浏览器口径是 `200px`，所以自己按 `val()/units()` 拼（% 给 `50%`，预定义值给 `auto`）。
static void computed_length_text(const css_length &len, char *buf, int cap)
{
    if(len.is_predefined())
    {
        std::snprintf(buf, (size_t) cap, "auto");
        return;
    }
    const float v = len.val();
    const char *u = "";
    switch(len.units())
    {
    case css_units_percentage: u = "%"; break;
    case css_units_in: u = "in"; break;
    case css_units_cm: u = "cm"; break;
    case css_units_mm: u = "mm"; break;
    case css_units_em: u = "em"; break;
    case css_units_ex: u = "ex"; break;
    case css_units_pt: u = "pt"; break;
    case css_units_pc: u = "pc"; break;
    case css_units_vw: u = "vw"; break;
    case css_units_vh: u = "vh"; break;
    case css_units_vmin: u = "vmin"; break;
    case css_units_vmax: u = "vmax"; break;
    case css_units_rem: u = "rem"; break;
    case css_units_ch: u = "ch"; break;
    default: u = "px"; break;
    }
    if(len.units() == css_units_percentage)
        std::snprintf(buf, (size_t) cap, "%.4g%%", (double) v);
    else
        std::snprintf(buf, (size_t) cap, "%.4g%s", (double) v, u);
}

static bool compat_transform_translate(const std::string &transform, float base_w, float base_h, float &dx, float &dy)
{
    std::string lower = transform;
    for(char &c : lower) c = (char) std::tolower((unsigned char) c);
    bool any = false;
    auto parse_one = [&](const char *name, bool x_axis, bool y_axis, bool three_d) {
        std::string key = std::string(name) + "(";
        size_t at = lower.find(key);
        if(at == std::string::npos) return;
        const char *p = transform.c_str() + at + key.size();
        while(*p == ' ') ++p;
        char *end = nullptr;
        float a = std::strtof(p, &end);
        if(end == p) return;
        auto unit_value = [&](float v, char *&q, float base) {
            while(*q == ' ') ++q;
            if(*q == '%') { ++q; return v / 100.0f * base; }
            if(*q == 'p' && *(q + 1) == 'x') { q += 2; return v; }
            return v;
        };
        float vx = unit_value(a, end, base_w);
        if(three_d)
        {
            dx += vx;
            any = true;
            while(*end == ' ') ++end;
            if(*end == ',')
            {
                ++end;
                float b = std::strtof(end, &end);
                float vy = unit_value(b, end, base_h);
                dy += vy;
            }
        } else if(x_axis)
        {
            dx += vx;
            any = true;
        } else if(y_axis)
        {
            dy += unit_value(a, end, base_h);
            any = true;
        } else
        {
            dx += vx;
            any = true;
            while(*end == ' ') ++end;
            if(*end == ',')
            {
                ++end;
                float b = std::strtof(end, &end);
                float vy = unit_value(b, end, base_h);
                dy += vy;
            }
        }
    };
    parse_one("translate3d", false, false, true);
    parse_one("translatex", true, false, false);
    parse_one("translatey", false, true, false);
    parse_one("translate", false, false, false);
    return any;
}

static int host_computed_style(void *user, lxb_dom_node_t *node, const char *prop, char *buf, int cap)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->doc || !node || !prop || !buf || cap < 2) return -1;
    litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, node);
    if(!el) return -1;

    const litehtml::css_properties &css = el->css();
    std::string                     name = prop;

    auto put = [&](const char *s) {
        int n = (int) std::strlen(s);
        if(n >= cap) n = cap - 1;
        std::memcpy(buf, s, (size_t) n);
        buf[n] = '\0';
        return n;
    };
    auto put_len = [&](const css_length &len) {
        computed_length_text(len, buf, cap);
        return (int) std::strlen(buf);
    };

    if(name == "display") return put(computed_display_text(css.get_display()));
    if(name == "position") return put(computed_position_text(css.get_position()));
    if(name == "visibility") return put(computed_visibility_text(css.get_visibility()));
    if(name == "overflow" || name == "overflow-x" || name == "overflow-y")
        return put(computed_overflow_text(css.get_overflow()));
    if(name == "text-align") return put(computed_align_text(css.get_text_align()));
    if(name == "z-index")
    {
        std::snprintf(buf, (size_t) cap, "%d", css.get_z_index());
        return (int) std::strlen(buf);
    }
    if(name == "color")
    {
        computed_color_text(css.get_color(), buf, cap);
        return (int) std::strlen(buf);
    }
    if(name == "background-color")
    {
        computed_color_text(css.get_bg().m_color, buf, cap);
        return (int) std::strlen(buf);
    }
    if(name == "filter") return put(css.get_filter().c_str());
    if(name == "color-scheme") return put(css.get_color_scheme().c_str());
    if(name == "box-shadow") return put(css.get_box_shadow().c_str());
    if(name == "outline") return put(css.get_outline().c_str());
    if(name == "outline-offset") return put(css.get_outline_offset().c_str());
    if(name == "object-fit") return put(css.get_object_fit().c_str());
    if(name == "object-position") return put(css.get_object_position().c_str());
    if(name == "text-shadow") return put(css.get_text_shadow().c_str());
    if(name == "table-layout") return put(css.is_table_layout_fixed() ? "fixed" : "auto");
    if(name == "letter-spacing")
    {
        pixel_t ls = css.get_letter_spacing();
        if(ls.value() == 0.0f) return put("normal");
        std::snprintf(buf, (size_t) cap, "%gpx", ls.value());
        return (int) std::strlen(buf);
    }
    if(name == "font-size")
    {
        std::snprintf(buf, (size_t) cap, "%dpx", (int) css.get_font_size());
        return (int) std::strlen(buf);
    }
    if(name == "line-height")
    {
        pixel_t lh = css.line_height().computed_value;
        if(lh.value() <= 0.0f) return put("normal");
        std::snprintf(buf, (size_t) cap, "%dpx", (int) lh);
        return (int) std::strlen(buf);
    }
    if(name == "width" || name == "height")
    {
        std::shared_ptr<litehtml::render_item> ri = el->get_render_item();
        int                                    v  = 0;
        if(ri) v = (int) (name == "width" ? ri->width() : ri->height());
        if(v <= 0)
        {
            if(name == "width") return put_len(css.get_width());
            return put_len(css.get_height());
        }
        std::snprintf(buf, (size_t) cap, "%dpx", v);
        return (int) std::strlen(buf);
    }
    if(name == "margin-top") return put_len(css.get_margins().top);
    if(name == "margin-right") return put_len(css.get_margins().right);
    if(name == "margin-bottom") return put_len(css.get_margins().bottom);
    if(name == "margin-left") return put_len(css.get_margins().left);
    if(name == "padding-top") return put_len(css.get_padding().top);
    if(name == "padding-right") return put_len(css.get_padding().right);
    if(name == "padding-bottom") return put_len(css.get_padding().bottom);
    if(name == "padding-left") return put_len(css.get_padding().left);
    if(name == "border-top-width") return put_len(css.get_borders().top.width);
    if(name == "border-right-width") return put_len(css.get_borders().right.width);
    if(name == "border-bottom-width") return put_len(css.get_borders().bottom.width);
    if(name == "border-left-width") return put_len(css.get_borders().left.width);
    if(name == "top") return put_len(css.get_offsets().top);
    if(name == "right") return put_len(css.get_offsets().right);
    if(name == "bottom") return put_len(css.get_offsets().bottom);
    if(name == "left") return put_len(css.get_offsets().left);
    // Opacity is now involved in the drawing; transform still only supports the translate subset, prepped to keep none.
    // opacity 现在参与绘制；transform 仍只支持 translate 子集，computed 先保持 none。
    if(name == "opacity")
    {
        std::snprintf(buf, (size_t) cap, "%g", css.get_opacity());
        return (int) std::strlen(buf);
    }
    if(name == "transform")
    {
        const std::string &tr = css.get_transform();
        if(tr.empty() || tr == "none") return put("none");
        litehtml::position box = el->get_placement();
        float dx = 0.0f, dy = 0.0f;
        if(compat_transform_translate(tr, (float) box.width, (float) box.height, dx, dy))
        {
            std::snprintf(buf, (size_t) cap, "matrix(1, 0, 0, 1, %.4g, %.4g)", (double) dx, (double) dy);
            return (int) std::strlen(buf);
        }
        return put("none");
    }

    return -1;
}

// Phase 10: The entire reconstruction will replace the entire element and the packaging will have to be rolled over by ** node**.
// Why do you need this step: litehtml's restore_scroll_views lives only in its own rebuild_render_tree,
// We're going to"Lexbor DOM → to build a new document", which doesn't move in a rolling position. The symptoms are specific:
// The page is replaced by a word in the scroll listening device, and the container immediately jumps back to the top, and the scrollbar is the equivalent of a"pollback shot".
// The node pointer remains the same between reconstructions (DOM permanent) so the node is the key.
// 阶段10：整棵重建会换掉全部元素，容器滚动位置必须按**节点**搬过去。
// 为什么需要这一步：litehtml 的 restore_scroll_views 只活在它自己的 rebuild_render_tree 里，
// 我们走的是"Lexbor DOM → 新建一棵 document"，那条路不搬滚动位置。症状很具体：
// 页面在 scroll 监听器里改一个字（→ 触发重建），容器立刻跳回顶部，滚动条等于"一碰就回弹"。
// 节点指针在两次重建之间不变（DOM 常驻），所以节点就是钥匙。
static void scroll_state_save(page *p)
{
    if(!p) return;
    p->scroll_state.clear();
    for(auto &kv : p->map)
    {
        if(!kv.first) continue;
        std::shared_ptr<render_item> ri = kv.first->get_render_item();
        if(!ri) continue;
        int top  = (int) ri->get_scroll_top();
        int left = (int) ri->get_scroll_left();
        // You don't have to move the container back to 0. The new tree is already 0.
        // 回到 0 的容器不用搬，新树本来就在 0
        if(top == 0 && left == 0) continue;
        page_scroll_state s;
        s.node = kv.second;
        s.top  = top;
        s.left = left;
        p->scroll_state.push_back(s);
    }
}

// Rebuild + render and then move back to the new tree. It had to wait until the end of the race -- scroll_view was built in a layout.
// This rolls from 0 to the target value (the opening value of scroll_view of the new tree must be 0) and the pick-up remains at the litehtml.
// 重建 + render 之后把位置搬回新树。必须等 render 跑完——scroll_view 是在布局里才建出来的。
// 这里从 0 开始滚到目标值（新树的 scroll_view 初值一定是 0），夹取仍然由 litehtml 负责。
static void scroll_state_restore(page *p)
{
    if(!p || p->scroll_state.empty()) return;
    for(const page_scroll_state &s : p->scroll_state)
    {
        litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, s.node);
        if(!el) continue;
        if(s.top) el->v_scroll((pixel_t) s.top);
        if(s.left) el->h_scroll((pixel_t) s.left);
    }
    p->scroll_state.clear();
}

// Event callback may change DOM (textContent / status/ attribute). The trees of the litehtml do not see these changes.
// It can only be reconstructed in its entirety — consistent with the treatment of the stage 3 script. Return 1 indicates reconstruction.
// 事件回调可能改了 DOM（textContent / style / 属性）。litehtml 的树看不到这些改动，
// 只能整棵重建——和阶段3 脚本执行后的处理一致。返回 1 表示重建过。
static int rebuild_if_dirty(page *p)
{
    if(!p || !p->js) return 0;
    if(!mini_ele::js_take_dirty(p->js)) return 0;

    // Phase 8: ** Do not retake a snapshot here**. JS It's finished.
    // Fingerprints and reconstructed prints are"new,"compared to zero.
    // After the click, the backtrack was changed, but the dirty zone was"no change."
    // The snapshot was taken only after the last time -- that's when it means"the way it's painted on the screen."
    // It's the old state of reconstruction to compare.
    // 阶段8：**不要在这里重拍快照**。JS 已经改完 DOM 才走到这里，此刻拍下来的
    // 指纹和重建后的指纹都是"新"的，比出来永远是 0（第一版就是这么把自己绕进去的：
    // 点击后 backtround 明明变了，脏区却算成"没变化"）。
    // 快照只在上一次 render 之后拍——那时它才代表"屏幕上现在画着的那个样子"，
    // 也正是重建后要拿来对比的旧状态。

    // Stage 10: Write down the rolling position of the containers in the old tree (the following line will replace p->map with a new tree)
    // 阶段10：先把旧树里各容器的滚动位置记下来（下面这行会把 p->map 换成新树的）
    scroll_state_save(p);

    document::ptr rebuilt =
        mini_ele::lexbor_build_document(p->lex, p->cont, litehtml::master_css, {}, &p->map,
                                        p->cont->base_dir, p->internal_head_styles);
    if(!rebuilt)
    {
        std::fprintf(stderr, "[page] 事件改了 DOM 但重建失败，保留旧渲染树\n");
        return 0;
    }

    p->doc       = rebuilt;
    // All old litehtml elements are invalidated and suspension is redecided;
    // Down_node It's Lexbor. It's re-established and it's still valid.
    // 旧的 litehtml 元素全部作废，悬停状态要重新判定；
    // down_node 是 Lexbor 节点、重建后依旧有效，保留它才能判定 click
    p->over_node = nullptr;

    // Phase 17 17:** No more empty packaging objects cache**. React put Fiber pointer by `__reactFiber$…`
    // Properties of this type are mounted directly on the DOM packaging object; every reconstruction is replaced with a new packaging object, and React cannot be found when clicking
    // Target fiber, event is not triggered by silence (Vue is not affected because it does not depend on the identity of the packaging object).
    // Lexbor removes nodes only from the parent chain, where the memory of the node is recovered during the life cycle of the document, so the preservation of the map is safe.
    // 阶段17 第十七片：**不再清空包装对象缓存**。React 把 fiber 指针以 `__reactFiber$…`
    // 之类的属性直接挂在 DOM 包装对象上；每次重建都换新包装对象，点击时 React 找不到
    // 目标 fiber，事件就静默不触发（Vue 不受影响，因为它不依赖包装对象身份）。
    // Lexbor 删除节点只是从父链摘下来，节点内存随文档生命周期回收，因此保留映射是安全的。

    // The sequence is crucial:** render and then roll**. Newly built document height is still zero,
    // If you pick first, the max_scroll will count as 0, and you will call back 0 (phase 7 measured).
    // Scrolling doesn't affect the layout, so the render does not have to reschedule after.
    // 顺序很关键：**先 render 再夹滚动**。刚建出来的 document 高度还是 0，
    // 如果先夹取，max_scroll 会算成 0，把 JS 刚设的 scrollTop 打回 0（阶段7 实测踩到）。
    // 滚动不影响布局，所以 render 之后再夹不用重新排一次。
    p->doc->render((pixel_t) p->width);
    scroll_state_restore(p);
    // Phase 50: DOM Synchronized frame tree after reconstruction - add/delete iframe, change src/srcdoc/sandbox
    // Both land here; the frame structure does not participate in the parent page layout, so just put it after the render.
    // 阶段50：DOM 重建后同步子帧树——新增/删除 iframe、改 src/srcdoc/sandbox
    // 都在这里落地；子帧结构不参与父页布局，所以放在 render 之后即可。
    sync_iframes(p);

    int max_scroll = (int) p->doc->height() - p->height;
    if(max_scroll < 0) max_scroll = 0;
    if(p->scroll_y > max_scroll) p->scroll_y = max_scroll;
    p->cont->scroll_y = p->scroll_y;

    // Reconstruction has cleared the suspension. If the pointer doesn't move and there's no new motion, you have to reset it at the last position.
    // Otherwise: hover and hand cursor will always die on the Timer Change page
    // 重建把悬停状态清掉了。指针没动、没有新的 motion，就得按最后位置重新判一次，
    // 否则 :hover 与手型光标在"定时器改 DOM"的页面上会一直是死的
    if(p->has_mouse)
    {
        p->doc->on_mouse_over((pixel_t) p->last_mx, (pixel_t) (p->last_my + p->scroll_y), (pixel_t) p->last_mx,
                              (pixel_t) p->last_my, [p](const position &box) { dirty_doc_box(p, box); });
        p->over_node = hit_node(p, p->last_mx, p->last_my, p->doc->get_over_element().get());
    }

    // The whole building = all elements may change their coordinates, but ** real change on the picture ** usually only a few boxes.
    // Phase 8: By snapshot diff, mark only the dirty area; redraw without change (return 0).
    // 整棵重建 = 所有元素坐标都可能变，但**画面上真的变了的地方**通常只有几个盒子。
    // 阶段8：按快照 diff 只标那块脏区；没变化就连重绘都省掉（返回 0）。
    int need = dirty_from_diff(p);
    // The new layout is the baseline for the next comparison
    // 新布局成为下一次比较的基线
    snap_take(p);

    // Stage 15, part two: DOM changes after rolling -- the premise of the blit is gone.
    // The original pixel was"the image before the scroll"and there was no change; and dirty_from_diff marked box
    // Because dirty_full has been set up and thrown away.
    // It's just back to the whole screen re-painting, so don't bet on those dozens of pixels.
    // 阶段15 第二片：滚动之后又发生了 DOM 变化 —— blit 的前提没了。
    // 原来的像素是"滚动之前的画面"，里面没有这次变化；而 dirty_from_diff 标出的盒子
    // 因为 dirty_full 已经立起来被丢掉了（老整屏路径不需要它们，现在需要）。
    // 这里直接退回整屏重绘，别拿"搬像素 + 补条"去赌那几十个像素错位。
    if(need && p->dirty_scroll)
    {
        p->dirty_scroll = 0;
        p->dirty_full   = 1;
    }
    return need;
}

/* ------------------------------ 阶段10：元素级滚动（overflow 容器） ------------------------------ */

// After a container rolls, there are three things to do: only dirty its own box, notice JS, and let JS change DOM take effect.
// Why is the dirty box used? Change
// (Change the sub-elements inside it, and then redraw them when drawing by pressing scroll_view.
// Why the scroll event doesn't bubble: the scroll of elements in the browser doesn't come to document.
// The code for listening to document class thinks the entire page is rolling (see R34).
// 一个容器滚完之后要做三件事：只脏它自己的盒子、通知 JS、让 JS 改的 DOM 生效。
// 为什么脏盒子用 get_placement()：容器自己的位置不会因为"自己内部滚动"而变
// （变的是它里面的子元素，绘制时按 scroll_view 的偏移裁剪后重画）。
// 为什么 scroll 事件不冒泡：浏览器里元素的 scroll 不会冒到 document，冒了会让
// "监听 document scroll"的代码以为整页在滚（见 R34）。
static void after_elem_scroll(page *p, const std::shared_ptr<element> &el, lxb_dom_node_t *node)
{
    if(!p || !el) return;

    // Coordinates in document space
    // 文档坐标
    position box = el->get_placement();
    int x0 = (int) box.x, y0 = (int) box.y - p->scroll_y;
    int x1 = x0 + (int) box.width, y1 = y0 + (int) box.height;
    // 2 px, same caliber as R31.
    // 边缘留 2 px，与 R31 同口径（容器边界上同样有抗锯齿溢出）
    x0 -= 2;
    y0 -= 2;
    x1 += 2;
    y1 += 2;

    long area = (long) (x1 - x0) * (long) (y1 - y0);
    if(area > (long) p->width * (long) p->height * 6L / 10L)
    {
        dirty_all(p, "容器滚动（范围过大）");
    } else
    {
        dirty_union_view(p, x0, y0, x1, y1);
    }

    ++p->scroll_count;
    if(p->scroll_count <= 3 || (p->scroll_count % 64) == 0)
    {
        std::fprintf(stderr, "[page] 容器滚动 #%d：脏区 %d,%d %dx%d\n", p->scroll_count, x0, y0, x1 - x0,
                     y1 - y0);
    }

    // Quickshot: The position of the sub-elements in the container has changed, but ** the image will soon be added to this dirty area.**
    // So the tree at this point is"the way it's going to be painted."If you don't do it again, next time.
    // Rebuild will use the old coordinates before rolling as a baseline and diff will report"20 boxes are fully moved"as a full-screen redraw (phase 10 is measured).
    // 快照重拍：容器里的子元素位置已经变了，但**画面马上就会被这块脏区补上**，
    // 所以此刻的树就是"即将画出来的样子"。不重拍的话，下一次（比如监听器改文字触发的）
    // 重建会拿滚动前的旧坐标做基线，diff 会报"20 个盒子全动了"退成整屏重绘（阶段10 实测）。
    snap_take(p);

    if(p->js && node && p->scroll_depth < 2)
    {
        p->scroll_depth++;
        mini_ele::js_dispatch_scroll(p->js, node);
        p->scroll_depth--;
        rebuild_if_dirty(p);
    }
}

// JS Read element scroll position: 0 = vertical; not a rolling container / Not all elements found return -1 (JS Layer press 0 back).
// Do not use element: v_scroll (0) when reading interface -- It's"how much to roll,"not"where to roll."
// Pass 0 back 0 forever. True offset on render_item (scroll_view * get_top / get_left).
// JS 读元素滚动位置：0 = 纵向；不是滚动容器 / 找不到元素都返回 -1（JS 层按 0 交回）。
// 注意别用 element::v_scroll(0) 当读接口——它是"滚多少"的动作，不是"滚到哪了"的状态，
// 传 0 永远返回 0。真实偏移在 render_item 上（scroll_view::get_top / get_left）。
static int host_elem_scroll(void *user, lxb_dom_node_t *node, int horizontal)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->doc || !node) return -1;
    litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, node);
    if(!el) return -1;
    std::shared_ptr<render_item> ri = el->get_render_item();
    if(!ri) return -1;
    return horizontal ? (int) ri->get_scroll_left() : (int) ri->get_scroll_top();
}

// JS Writing element scrolling position: absolute value → increment delivered to v_scroll / h_scroll (retributed to scroll_view of lithtml),
// It's really dirty + send scroll.
// JS 写元素滚动位置：绝对值 → 增量交给 v_scroll/h_scroll（夹取在 litehtml 的 scroll_view 里），
// 真的动了才标脏 + 派发 scroll（和浏览器一致：设到同一个值不发事件）。
static void host_set_elem_scroll(void *user, lxb_dom_node_t *node, int horizontal, int value)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->doc || !node) return;
    litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, node);
    if(!el) return;

    int cur = host_elem_scroll(user, node, horizontal);
    if(cur < 0) cur = 0;
    int delta = value - cur;
    if(delta == 0) return;

    int moved = horizontal ? (int) el->h_scroll((pixel_t) delta) : (int) el->v_scroll((pixel_t) delta);
    if(moved == 0)
    {
        // To the boundary, or this element is not an overflow container at all. It's just like the browser.
        // But the first few times, in case, the author thought"no response"was bug.
        // 到边界，或者这个元素压根不是 overflow 容器。和浏览器一样静默夹取，
        // 但头几次打一句，免得 JS 作者以为"设了没反应"是 bug
        if(p->elem_scroll_warn < 3)
        {
            std::fprintf(stderr,
                         "[page] scroll%s 写不动：目标 %d，当前 %d（元素不是 overflow:auto/scroll 容器，或已到边界）\n",
                         horizontal ? "Left" : "Top", value, cur);
            ++p->elem_scroll_warn;
        }
        return;
    }
    after_elem_scroll(p, el->shared_from_this(), node);
}

// Phase 11: Maximum rolling position of ** of a container** (content dimensions - visual mouth dimensions).
// Scroll_view of typehtml has get_max_v_scroll / h_scroll, but m_scroll_view is programmed,
// Render_item Didn't show it. Can v_scroll / h_scroll ** self-load and return actual
// Move volume**, so"Roll to the extreme and roll back"can get the exact upper bounds: two calls to strict opposites (m_top accurately back to original values),
// This period does not trigger redrawing, no incidents and no snapshots. If it is not a rolling container, v_scroll returns permanently to 0, the upper boundary is 0.
// 阶段11：一个容器的**最大滚动位置**（内容尺寸 - 视口尺寸）。
// litehtml 的 scroll_view 有 get_max_v_scroll/h_scroll，但 m_scroll_view 是 protected、
// render_item 没把它露出来（R1 不能改库源码）。可 v_scroll/h_scroll **自带夹取并返回实际
// 移动量**，于是"滚到极远再滚回来"就能拿到精确上界：两次调用严格互逆（m_top 精确回到原值），
// 期间不触发重绘、不发事件、不拍快照。不是滚动容器时 v_scroll 恒返回 0，上界就是 0。
static int scroll_max_of(render_item &ri, int horizontal)
{
    int     cur   = horizontal ? (int) ri.get_scroll_left() : (int) ri.get_scroll_top();
    pixel_t far   = (pixel_t) (1 << 24);
    int     moved = horizontal ? (int) ri.h_scroll(far) : (int) ri.v_scroll(far);
    if(moved != 0) horizontal ? ri.h_scroll((pixel_t) (-moved)) : ri.v_scroll((pixel_t) (-moved));
    return cur + moved;
}

// OffsetParent: recent location!=static, or body / table-cell.
// Fixed elements and body/html do not own.
// offsetParent：最近的定位祖先（position != static），或 body / table-cell。
// fixed 元素和 body/html 自己没有 offsetParent。
static litehtml::element *offset_parent_of(litehtml::element *el)
{
    if(!el) return nullptr;
    if(el->css().get_position() == litehtml::element_position_fixed) return nullptr;
    if(el->is_root() || el->tag() == litehtml::_body_) return nullptr;
    for(litehtml::element::ptr p = el->parent(); p; p = p->parent())
    {
        if(p->is_root()) return nullptr;
        if(p->css().get_position() != litehtml::element_position_static) return p.get();
        if(p->tag() == litehtml::_body_ || p->tag() == litehtml::_td_ || p->tag() == litehtml::_th_ ||
           p->tag() == litehtml::_table_)
            return p.get();
    }
    return nullptr;
}

// Phase 11: Elemental geometry. This is the one where you take the"litehtml"from the box.
// So scroll Height = maximum Height + scroll with v_scroll pick-up **: ** When rolling through
// This post is part of our special coverage Global Voices 2011. OffsetLeft/Top relative to ffsetParent
// Outer border (browser caliber), get BoundingClientRect and remove the document coordinates js_metric_doc_ *.
// Known approximation: overflow:hidden / witness does not have scroll_view, scrollHeight only returns the height of the box
// (The browser will give a height for content, and this project has no open interface for content dimensions).
// 阶段11：元素几何。client/offset 直接取布局盒子（litehtml 的 m_pos 就是它自己的滚动视口，
// 所以 scrollHeight = clientHeight + 最大滚动 与 v_scroll 的夹取口径**自洽**：滚到底时
// scrollTop + clientHeight 一定等于 scrollHeight）。offsetLeft/Top 相对 offsetParent 的
// 外边框（浏览器口径），getBoundingClientRect 另走文档坐标（js_metric_doc_*）。
// 已知近似：overflow:hidden / visible 的元素没有 scroll_view，scrollHeight 只能交回盒子高度
// （浏览器那边会给出内容高度，本工程没有"内容尺寸"的公开接口）。
static int host_elem_metric(void *user, lxb_dom_node_t *node, int which)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->doc || !node) return -1;
    // React/Ant's portal tree just came in: right now, litehtml is parked in the tree in the front frame.
    // Get BoundingClientRect full zero. The browser is a synchronized layout, and the trees are rebuilt here.
    // React/Ant 的 portal 子树是刚 append 进来的：此刻 litehtml 还停在上一帧的树，
    // getBoundingClientRect 会读成全 0。浏览器是同步布局，这里也先把脏树重建掉。
    rebuild_if_dirty(p);
    litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, node);
    if(!el) return -1;
    std::shared_ptr<render_item> ri = el->get_render_item();
    if(!ri) return -1;

    const int cw = (int) ri->pos().width;
    const int ch = (int) ri->pos().height;
    // Pos() of forumhtml is center-box; browser getBoundingClientRect() /offsetWidth is border-box,
    // ClintWidth is paddy-box. The first three were sent directly to the center-box, with the padding card/input box
    // The position will be skewed and the altitude will be reduced, and the assembly library will therefore calculate the position of the ballistic layer.
    // litehtml 的 pos() 是 content-box；浏览器 getBoundingClientRect()/offsetWidth 是 border-box，
    // clientWidth 是 padding-box。之前三者都直接交 content-box，带 padding 的卡片/输入框
    // 位置会偏、高度会少一截，组件库据此算弹层位置就会错位。
    const margins &pad = ri->get_paddings();
    const margins &bor = ri->get_borders();
    const position placement = ri->get_placement();
    const int border_left = (int) placement.x - (int) pad.left - (int) bor.left;
    const int border_top  = (int) placement.y - (int) pad.top - (int) bor.top;
    const int border_w    = cw + (int) pad.width() + (int) bor.width();
    const int border_h    = ch + (int) pad.height() + (int) bor.height();
    const int padding_w   = cw + (int) pad.width();
    const int padding_h   = ch + (int) pad.height();

    // OffsetLeft/Top is the relative layout position of infsetParent, not the document coordinates, and does not contain the visual shift of transform.
    // The assembly library will use `selected.offsetLeft` to calculate the slider/twirl slot shift; directly to document x before setting the slider
    // It's still on the screen coordinates (Element Plus's segmented so that the slider slides out of sight).
    // offsetLeft/Top 是相对 offsetParent 的布局位置，不是文档坐标，也不含 transform 的视觉位移。
    // 组件库会用 `selected.offsetLeft` 算滑块/游标位移；之前直接给文档 x，设置面板滑动后
    // 拿到的还是屏幕坐标（Element Plus 的 segmented 因此把滑块 translate 到视口外）。
    int offset_left = border_left - (int) ri->transform_dx();
    int offset_top  = border_top - (int) ri->transform_dy();
    if(litehtml::element *op = offset_parent_of(el))
    {
        if(std::shared_ptr<render_item> pri = op->get_render_item())
        {
            const position parent_pos = pri->get_placement();
            const margins &op_pad     = pri->get_paddings();
            const margins &op_bor     = pri->get_borders();
            offset_left -= (int) parent_pos.x - (int) op_pad.left - (int) op_bor.left;
            offset_top -= (int) parent_pos.y - (int) op_pad.top - (int) op_bor.top;
        }
    }

    switch(which)
    {
    case mini_ele::js_metric_client_width: return padding_w;
    case mini_ele::js_metric_client_height: return padding_h;
    case mini_ele::js_metric_offset_width:  return border_w;
    case mini_ele::js_metric_scroll_width:  return padding_w + scroll_max_of(*ri, 1);
    case mini_ele::js_metric_offset_height: return border_h;
    case mini_ele::js_metric_scroll_height: return padding_h + scroll_max_of(*ri, 0);
    case mini_ele::js_metric_offset_left: return offset_left;
    case mini_ele::js_metric_offset_top:  return offset_top;
    case mini_ele::js_metric_doc_left:    return border_left;
    case mini_ele::js_metric_doc_top:     return border_top;
    }
    return -1;
}

// The version of the DOM node for the `element.offsetParent` level of the JS layer.
// offsetParent 的 DOM 节点版本，给 JS 层的 `element.offsetParent` 用。
static lxb_dom_node_t *host_offset_parent(void *user, lxb_dom_node_t *node)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->doc || !node) return nullptr;
    litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, node);
    if(!el) return nullptr;
    litehtml::element *op = offset_parent_of(el);
    if(!op) return nullptr;
    return mini_ele::lexbor_node_for_element(p->map, op);
}

// Stage 14: Canvas finish painting only the box of this element is dirty.
// Here** no tree, no dirty**: the canvas is changing every frame, re-establishing the rendering tree will turn 60fps into a single bit.
// The box takes the document coordinates given in the layout (pos()), and the scroll offset is replaced by the view mouth coordinates;
// The canvas hasn't yet render_item (e.g. CSS display:none) done anything -- anyway, it can't be seen.
// 阶段14：canvas 画完一下 → 只把这个元素的盒子标脏。
// 这里**不建树、不置 dirty**：画布每帧都在变，重建渲染树会把 60fps 变成个位数。
// 盒子取布局给出的文档坐标（pos()），减滚动偏移换成视口坐标；
// 画布还没有 render_item（比如 CSS 里 display:none）时什么都不做——反正也看不见。
static void host_invalidate_node(void *user, lxb_dom_node_t *node)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->doc || !node) return;

    p->canvas_pending = 1;

    litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, node);
    if(!el) return;
    std::shared_ptr<render_item> ri = el->get_render_item();
    if(!ri) return;

    // Document coordinates; pos() cannot be trusted, see draw_canvases
    // 文档坐标；pos() 对 canvas 不可靠，见 draw_canvases
    const position &box = ri->get_placement();
    if((float) box.width <= 0.0f || (float) box.height <= 0.0f) return;

    int x0 = (int) box.x;
    int y0 = (int) box.y - p->scroll_y;
    dirty_union_view(p, x0, y0, x0 + (int) box.width, y0 + (int) box.height);
}

// Stage 15: `document.title ="…"` drop point.
// Save text only in page: :title, ** Here do not touch SDL ** (R2: Page Layer does not know window).
// Main cycle takes page_title() of each frame compared to"Last set title"once.
// It's like,"Return it once.""Easier to cover it.""Script to fix the path."
// Cuts to the last full UTF -8 character (cannot split the middle text in half and the window title will be broken).
// 阶段15：`document.title = "…"` 的落点。
// 只把文字存进 page::title，**这里不碰 SDL**（R2：页面层不认识窗口）。
// 主循环每帧拿 page_title() 跟"上次设过的标题"比一次，变了才调 SDL_SetWindowTitle——
// 比"改一次就回调一次 SDL"省事，也顺手覆盖了"脚本刚跑完标题就定下来"的载入路径。
// 截断时裁到最后一个完整 UTF-8 字符（不能把中文字节劈两半，窗口标题会变乱码）。
static void host_set_title(void *user, const char *text)
{
    page *p = static_cast<page *>(user);
    if(!p) return;
    if(!text) text = "";

    size_t len = strlen(text);
    size_t cap = sizeof p->title - 1;
    if(len > cap)
    {
        len = cap;
        // Back to character start: 10xxx is not a starting point
        // 往回退到字符起点：连续字节 10xxxxxx 不算起点
        while(len > 0 && (text[len] & 0xC0) == 0x80) len--;
    }
    memcpy(p->title, text, len);
    p->title[len] = '\0';
}

// Stage 35: file:/// URL Windows paths; cross-document navigation and document-level retreat sharing.
// Query/hash does not belong to the filename, which is lost; %x is restored; / Turn \ flat.
// 阶段35：file:/// URL → Windows 路径；跨文档导航和文档级回退共用。
// query/hash 不属于文件名，丢掉；%xx 还原；/ 转 \ 统一。
int page_url_to_path(const char *url, char *out, int cap)
{
    if(!url || !out || cap <= 0) return 0;
    std::string u(url);
    if(u.rfind("file:///", 0) != 0) return 0;

    std::string path = u.substr(8);
    size_t      cut  = path.find_first_of("?#");
    if(cut != std::string::npos) path.resize(cut);

    std::string dec;
    dec.reserve(path.size());
    for(size_t i = 0; i < path.size(); ++i)
    {
        if(path[i] == '%' && i + 2 < path.size() && isxdigit((unsigned char) path[i + 1]) &&
           isxdigit((unsigned char) path[i + 2]))
        {
            auto hex = [](char c) -> int {
                if(c >= '0' && c <= '9') return c - '0';
                if(c >= 'a' && c <= 'f') return c - 'a' + 10;
                if(c >= 'A' && c <= 'F') return c - 'A' + 10;
                return 0;
            };
            dec.push_back((char) ((hex(path[i + 1]) << 4) | hex(path[i + 2])));
            i += 2;
        }
        else
        {
            dec.push_back(path[i] == '/' ? '\\' : path[i]);
        }
    }
    if(dec.empty()) return 0;
    snprintf(out, (size_t) cap, "%s", dec.c_str());
    return 1;
}

int page_get_href(page_t *p, char *out, int cap)
{
    if(!p || !p->js) return 0;
    return js_engine_get_href(p->js, out, cap);
}

// Stage 34: JS Cross-document Navigator Only Remember Intent, Do not Destroy Pages.
// 阶段34：JS 跨文档导航 → 只记意图，不销毁页面。
static int host_request_navigation(void *user, const char *url, int replace)
{
    page *p = static_cast<page *>(user);
    if(!p || !url) return 0;
    std::string u(url);
    const bool http_url = u.compare(0, 7, "http://") == 0 || u.compare(0, 8, "https://") == 0;
    if(!http_url && u.rfind("file:///", 0) != 0) return 0;

    if(http_url)
    {
        // Stage 37: HTTP The document does not have the local path process, URL which itself is the target.
        // 阶段37：HTTP 文档没有“本地路径”这道工序，URL 本身就是载入目标。
        p->pending_nav         = u;
        p->pending_nav_url     = u;
        p->pending_nav_replace = replace ? 1 : 0;
        return 1;
    }

    char pathbuf[2048];
    if(!page_url_to_path(u.c_str(), pathbuf, (int) sizeof pathbuf)) return 0;
    std::string path(pathbuf);

    p->pending_nav         = path;
    p->pending_nav_url     = u;
    p->pending_nav_replace = replace ? 1 : 0;
    return 1;
}

static int host_request_reload(void *user)
{
    page *p = static_cast<page *>(user);
    if(!p) return 0;
    char href[2048];
    if(js_engine_get_href(p->js, href, (int) sizeof href)) p->pending_reload_url = href;
    else p->pending_reload_url.clear();
    p->pending_reload = 1;
    return 1;
}

// Stage 35: history bar goes to the boundary on this page
// 阶段35：history 栈走到本页边界 → 记一笔 delta，主循环按标签的文档栈重建。
static int host_request_history_go(void *user, int delta)
{
    page *p = static_cast<page *>(user);
    if(!p || delta == 0) return 0;
    p->pending_history       = 1;
    p->pending_history_delta = delta;
    return 1;
}

static int host_history_length(void *user)
{
    page *p = static_cast<page *>(user);
    return p ? p->doc_history_len : 0;
}

// Phase 36/37: `<a target="_blank">` Acceptance of local documents and http(s). Here's only URL,
// Plugs/loads are done by the main cycle; the file path decodes are also in the main cycle, avoiding maintaining two branches on the page level.
// 阶段36/37：`<a target="_blank">` 接受本地文件和 http(s)。这里只记 URL，
// 插标签/载入由主循环做；文件路径解码也在主循环，避免页面层维护两套分支。
static int host_request_new_tab(void *user, const char *url)
{
    page *p = static_cast<page *>(user);
    if(!p || !url || !url[0]) return 0;
    std::string u(url);
    const bool http_url = u.compare(0, 7, "http://") == 0 || u.compare(0, 8, "https://") == 0;
    if(!http_url)
    {
        if(u.rfind("file:///", 0) != 0) return 0;
        char pathbuf[2048];
        if(!page_url_to_path(u.c_str(), pathbuf, (int) sizeof pathbuf)) return 0;
    }
    p->pending_new_tab_url = u;
    p->pending_new_tab     = 1;
    return 1;
}

int page_take_history(page_t *p, int *delta)
{
    if(!p || !p->pending_history) return 0;
    if(delta) *delta = p->pending_history_delta;
    p->pending_history       = 0;
    p->pending_history_delta = 0;
    return 1;
}

void page_set_doc_history_len(page_t *p, int len)
{
    if(p) p->doc_history_len = len < 0 ? 0 : len;
}

int page_take_navigation(page_t *p, char *out, int cap, int *replace, char *url_out, int url_cap)
{
    if(!p || p->pending_nav.empty()) return 0;
    if(out && cap > 0) snprintf(out, (size_t) cap, "%s", p->pending_nav.c_str());
    if(url_out && url_cap > 0) snprintf(url_out, (size_t) url_cap, "%s", p->pending_nav_url.c_str());
    if(replace) *replace = p->pending_nav_replace;
    p->pending_nav.clear();
    p->pending_nav_url.clear();
    p->pending_nav_replace = 0;
    return 1;
}

int page_take_reload(page_t *p, char *url_out, int url_cap)
{
    if(!p || !p->pending_reload) return 0;
    if(url_out && url_cap > 0) snprintf(url_out, (size_t) url_cap, "%s", p->pending_reload_url.c_str());
    p->pending_reload     = 0;
    p->pending_reload_url.clear();
    return 1;
}

int page_take_new_tab(page_t *p, char *url_out, int url_cap)
{
    if(!p || !p->pending_new_tab) return 0;
    if(url_out && url_cap > 0) snprintf(url_out, (size_t) url_cap, "%s", p->pending_new_tab_url.c_str());
    p->pending_new_tab = 0;
    p->pending_new_tab_url.clear();
    return 1;
}

int page_mouse_move(page_t *p, int x, int y)
{
    if(!p || !p->doc) return 0;

    int             lx = 0, ly = 0;
    embedded_frame *f = frame_at(p, x, y, &lx, &ly);
    if(f && f->child)
    {
        p->last_mx   = x;
        p->last_my   = y;
        p->has_mouse = 1;
        if(p->hover_frame && p->hover_frame != f)
        {
            if(p->hover_frame->child) page_mouse_leave(p->hover_frame->child);
            dirty_frame(p, p->hover_frame);
        }
        p->hover_frame = f;
        if(p->over_node != f->node)
        {
            if(p->js && p->over_node) mini_ele::js_dispatch(p->js, p->over_node, "mouseout", x, y, 0);
            if(p->js) mini_ele::js_dispatch(p->js, f->node, "mouseover", x, y, 0);
            p->over_node = f->node;
        }
        page_mouse_move(f->child, lx, ly);
        dirty_frame(p, f);
        return 1;
    }
    if(p->hover_frame)
    {
        if(p->hover_frame->child) page_mouse_leave(p->hover_frame->child);
        dirty_frame(p, p->hover_frame);
        p->hover_frame = nullptr;
    }

    p->last_mx   = x;
    p->last_my   = y;
    p->has_mouse = 1;

    // The coordinates of the document are the coordinates of the document.
    // litehtml 的坐标是文档坐标，命中测试要先把滚动偏移加回来
    bool need = p->doc->on_mouse_over((pixel_t) x, (pixel_t) (y + p->scroll_y), (pixel_t) x, (pixel_t) y,
                                      [p](const position &box) { dirty_doc_box(p, box); });

    lxb_dom_node_t *node = hit_node(p, x, y, p->doc->get_over_element().get());
    if(node != p->over_node)
    {
        if(p->js)
        {
            if(p->over_node) mini_ele::js_dispatch(p->js, p->over_node, "mouseout", x, y, 0);
            if(node) mini_ele::js_dispatch(p->js, node, "mouseover", x, y, 0);
        }
        p->over_node = node;
        need         = true;
    }

    // Stage 68: Add generic motion. Previously sent only mouseover/out, drag on page
    // (canvas rotation, custom slider) cannot receive movement. The bubble is handled by js_dispatch.
    // 阶段68：补上通用 mousemove。此前只派发 mouseover/out，页面里的拖拽
    // （canvas 旋转、自定义滑块）收不到移动。冒泡由 js_dispatch 处理。
    if(p->js && node) mini_ele::js_dispatch(p->js, node, "mousemove", x, y, 0);

    if(rebuild_if_dirty(p)) need = true;
    return need ? 1 : 0;
}

int page_mouse_leave(page_t *p)
{
    if(!p || !p->doc) return 0;
    bool need = false;
    if(p->hover_frame && p->hover_frame->child)
    {
        need = page_mouse_leave(p->hover_frame->child) != 0;
        dirty_frame(p, p->hover_frame);
        p->hover_frame = nullptr;
    }
    need |= p->doc->on_mouse_leave([p](const position &box) { dirty_doc_box(p, box); });
    p->has_mouse = 0;
    if(p->over_node)
    {
        if(p->js) mini_ele::js_dispatch(p->js, p->over_node, "mouseout", 0, 0, 0);
        p->over_node = nullptr;
        need         = true;
    }
    if(rebuild_if_dirty(p)) need = true;
    return need ? 1 : 0;
}

// Phase 17 12: The two supporting definitions are in the editorial block (more) and double-clicking lines are to be stated first.
// 阶段17 第十二片：这两个辅助定义在编辑块（更后面），双击选行要先声明。
static size_t line_start_of(const std::string &s, size_t caret);
static size_t line_end_of(const std::string &s, size_t caret);
static std::string input_value(lxb_dom_node_t *n);
static int         caret_clamp(int caret, size_t len);

int page_mouse_down(page_t *p, int x, int y, int button)
{
    if(!p || !p->doc) return 0;

    // Stage 50: See if it's on the frame scrollbar. If you hit it, you're gonna have to take over and drag it.
    // To the subpage (the subpage does not know the existence of the overlay scrollbar).
    // 阶段50：先看是不是点在子帧滚动条上。命中就由父页接管拖动，不把事件
    // 投给子页（子页根本不知道这条 overlay 滚动条的存在）。
    int local_sy = 0;
    embedded_frame *sb = frame_scrollbar_at(p, x, y, &local_sy);
    if(sb && sb->child && button == 0)
    {
        frame_box b;
        int ty = 0, th = 0;
        if(frame_box_for(p, sb, b))
        {
            frame_scrollbar_geom(p, sb, b, &ty, &th);
            if(local_sy >= ty && local_sy < ty + th)
                p->scroll_grab = local_sy - ty;
            else
            {
                p->scroll_grab = th / 2;
                frame_scrollbar_drag_to(p, sb, local_sy, p->scroll_grab);
            }
        }
        p->scroll_frame = sb;
        p->down_frame   = nullptr;
        return 1;
    }

    int             lx = 0, ly = 0;
    embedded_frame *f = frame_at(p, x, y, &lx, &ly);
    if(f && f->child)
    {
        p->active_frame = f;
        p->down_frame   = f;
        p->hover_frame  = f;
        if(p->edit_node) page_focus_set(p, nullptr);
        page_mouse_down(f->child, lx, ly, button);
        dirty_frame(p, f);
        return 1;
    }
    p->down_frame   = nullptr;
    p->active_frame = nullptr;

    bool need = p->doc->on_lbutton_down((pixel_t) x, (pixel_t) (y + p->scroll_y), (pixel_t) x, (pixel_t) y,
                                        [p](const position &box) { dirty_doc_box(p, box); });

    lxb_dom_node_t *node = hit_node(p, x, y, p->doc->get_over_element().get());
    p->down_node         = node;
    p->over_node         = node;

    if(p->js && node) mini_ele::js_dispatch(p->js, node, "mousedown", x, y, button);

    // Stage 16: Browser 'point input box 'is two default actions -- focus + x cursor by clicking.
    // Order is important: focus first (inside edit_begin, drop the cursor at the end) and then press x to cover it,
    // Otherwise, a box that already has content will always end (stage 16, first line is the scene).
    // Click outside the input box to lose focus (blur at mosedown stage, not equal to mouseup).
    // 阶段16 第二片：浏览器"点进输入框"是两条默认动作——聚焦 + 按点击的 x 定光标。
    // 顺序很重要：先聚焦（里面会走 edit_begin，把光标放到末尾），再按 x 覆盖掉，
    // 否则点进一个已有内容的框会永远落到末尾（阶段16 第一片就是那个现场）。
    // 点到输入框以外则失焦（浏览器在 mousedown 阶段就 blur，不等 mouseup）。
    lxb_dom_node_t *input = input_ancestor(node);
    if(input)
    {
        if(p->focus_node != input && page_focus_set(p, input)) need = true;
        int b = edit_byte_at_x(p, input, x);
        if(b >= 0 && (p->edit_caret != b || p->edit_sel_anchor >= 0))
        {
            p->edit_caret      = b;
            p->edit_sel_anchor = -1;
            dirty_edit_box(p);
            need = true;
        }
    } else if(p->edit_node)
    {
        if(page_focus_set(p, nullptr)) need = true;
    }

    if(rebuild_if_dirty(p)) need = true;
    return (need || node) ? 1 : 0;
}

// Stage 17 12: Double-click the word / Three-click the line. Only in the editing box is meaningful; common clicks are maintained elsewhere.
// 阶段17 第十二片：双击选词 / 三击选行。只有编辑框里有意义；其他地方保持普通点击。
int page_mouse_down_clicks(page_t *p, int x, int y, int button, int clicks)
{
    if(!p || !p->doc) return 0;
    {
        int local_sy = 0;
        if(frame_scrollbar_at(p, x, y, &local_sy)) return page_mouse_down(p, x, y, button);
    }
    int             lx = 0, ly = 0;
    embedded_frame *f = frame_at(p, x, y, &lx, &ly);
    if(f && f->child)
    {
        p->active_frame = f;
        p->down_frame   = f;
        p->hover_frame  = f;
        if(p->edit_node) page_focus_set(p, nullptr);
        page_mouse_down_clicks(f->child, lx, ly, button, clicks);
        dirty_frame(p, f);
        return 1;
    }
    int need = page_mouse_down(p, x, y, button);
    if(!need || !p || !p->edit_node || p->edit_node != p->focus_node || button != 1 || clicks < 2) return need;

    std::string val = input_value(p->edit_node);
    size_t      caret = (size_t) caret_clamp(p->edit_caret, val.size());
    size_t      lo = caret, hi = caret;

    if(clicks >= 3)
    {
        lo = line_start_of(val, caret);
        hi = line_end_of(val, caret);
    } else
    {
        auto word = [](unsigned char c) {
            return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                   c == '_' || c >= 0x80;
        };
        if(caret > 0 && (caret == val.size() || !word((unsigned char) val[caret])) &&
           word((unsigned char) val[caret - 1]))
            caret--;
        while(lo > 0 && word((unsigned char) val[lo - 1])) lo--;
        while(hi < val.size() && word((unsigned char) val[hi])) hi++;
    }

    if(lo != hi)
    {
        p->edit_sel_anchor = (int) lo;
        p->edit_caret      = (int) hi;
        dirty_edit_box(p);
        p->edit_changed = 0;
        return 1;
    }
    return need;
}

int page_mouse_up(page_t *p, int x, int y, int button)
{
    if(!p || !p->doc) return 0;

    if(p->scroll_frame)
    {
        embedded_frame *f = p->scroll_frame;
        p->scroll_frame = nullptr;
        p->scroll_grab  = 0;
        dirty_frame(p, f);
        return 1;
    }

    if(p->down_frame && p->down_frame->child)
    {
        frame_box b;
        if(frame_box_for(p, p->down_frame, b))
        {
            page_mouse_up(p->down_frame->child, x - b.x, y - (b.y - p->scroll_y), button);
            dirty_frame(p, p->down_frame);
        }
        p->down_frame = nullptr;
        return 1;
    }
    p->down_frame = nullptr;

    bool need = p->doc->on_lbutton_up((pixel_t) x, (pixel_t) (y + p->scroll_y), (pixel_t) x, (pixel_t) y,
                                      [p](const position &box) { dirty_doc_box(p, box); });

    lxb_dom_node_t *node = hit_node(p, x, y, p->doc->get_over_element().get());
    if(p->js && node) mini_ele::js_dispatch(p->js, node, "mouseup", x, y, button);

    // Click to count click (same as browser; drag out and release).
    // Stage 16, second piece, plus one: press `<input>` when point is in, or lift, the element and the text node inside it, respectively.
    // The node pointer is different but still the same input box -- real browsers judge by"nearest public ancestors"and here compare to input ancestors.
    // 按下与抬起落在同一个节点上才算 click（和浏览器一致；拖出去再松手不算）。
    // 阶段16 第二片补一条：点进 `<input>` 时按下/抬起可能分别命中"元素"与"它内部的文本节点"，
    // 节点指针不同但仍是同一个输入框 —— 真实浏览器按"最近的公共祖先"判定，这里比到 input 祖先。
    bool same = (node && node == p->down_node);
    if(!same && node && p->down_node)
    {
        lxb_dom_node_t *a = input_ancestor(node);
        lxb_dom_node_t *b = input_ancestor(p->down_node);
        if(a && a == b) same = true;
    }
    if(getenv("WEBGLANCE_DIAG"))
        fprintf(stderr, "[diag] LUP %d,%d node=%p down=%p same=%d\n", x, y, (void *) node,
                (void *) p->down_node, (int) same);
    if(p->js && node && same)
    {
        mini_ele::js_dispatch(p->js, node, "click", x, y, button);
    }
    p->down_node = nullptr;

    if(rebuild_if_dirty(p)) need = true;
    return (need || node) ? 1 : 0;
}

int page_scroll(page_t *p, int delta_y)
{
    if(!p || !p->doc) return 0;

    int max_scroll = (int) p->doc->height() - p->height;
    if(max_scroll < 0) max_scroll = 0;

    int next = p->scroll_y + delta_y;
    if(next < 0) next = 0;
    if(next > max_scroll) next = max_scroll;
    if(next == p->scroll_y) return 0;

    p->scroll_y       = next;
    p->cont->scroll_y = next;
    // The previously suspended elements after rolling may no longer be under the mouse and will be redecided next time
    // 滚动后原来悬停的元素可能已经不在鼠标下，交给下一次 mouse_move 重新判定
    p->over_node = nullptr;
    // The whole screen has been flattened and the dirt zone can only be full screened; but marked"moveable"--
    // The next frame page_render_dirty will move the pixels once, then the one that comes out.
    // 整屏内容都平移了，脏区只能给全屏；但标成"可搬"——
    // 下一帧 page_render_dirty 会先把像素按位移搬一次，再补露出来的那一条
    dirty_all_scroll(p);

    // Stage 7: Notification JS (scroll event is a bubble end on document, so document.addEventListener ("scroll")
    // Copy that. The echo may change DOM or the scrollTop -- deep enough to avoid triggers.
    // 阶段7：通知 JS（scroll 事件在 document 上是冒泡终点，所以 document.addEventListener("scroll")
    // 能收到）。回调里可能改 DOM，也可能再改 scrollTop——深度挡一层防互相触发
    if(p->js && p->lex && p->scroll_depth < 2)
    {
        p->scroll_depth++;
        mini_ele::js_dispatch_simple(p->js, mini_ele::lexbor_document_node(p->lex), "scroll");
        p->scroll_depth--;
        rebuild_if_dirty(p);
    }
    return 1;
}

int page_scroll_y(page_t *p)
{
    return p ? p->scroll_y : 0;
}

// Phase 15: Set the scrolling position to an absolute value (restoration after heavy load/cutting).
// Walk page_scroll incremental interfaces, grab, mark, send JS scrolls all over the site and do not repeat the second set.
// 阶段15：把滚动位置设成绝对值（重载/切页后恢复位置用）。
// 走 page_scroll 的增量接口，夹取、标脏、给 JS 派发 scroll 全在那一处，不重复实现第二套。
void page_scroll_to(page_t *p, int y)
{
    if(!p || !p->doc) return;
    if(y < 0) y = 0;
    // It returns to 0 when it's in target position, not white.
    // 已经在目标位置时它自己返回 0，不白标脏
    page_scroll(p, y - p->scroll_y);
}

// Phase 7: Rolling wheel. First put the Wheel event to JS (Target = current suspended element, no document),
// Back to preventDefaault without rolling -- same as the browser.
// Why does the target use over_node : the wheel carries its own coordinates, but"what element is under this coordinates"is hit once by the litehtml;
// No motion wheel (automated script) no over_node at which point it degenerates to roll document (no hit test),
// R24's read-only spirit.
// 阶段7：滚轮。先把 wheel 事件投给 JS（目标 = 当前悬停元素，没有就投给 document），
// 回调里 preventDefault 了就不滚——和浏览器一致。
// 目标为什么用 over_node：滚轮自带坐标，但"这个坐标下是哪个元素"要靠 litehtml 命中一次；
// 没有 motion 的滚轮（自动化脚本）没有 over_node，此时退化成滚 document（不做命中测试，
// 免得把悬停状态搞脏，R24 的只读精神）。
int page_wheel(page_t *p, int x, int y, int delta_y)
{
    if(!p || !p->doc || delta_y == 0) return 0;

    int             lx = 0, ly = 0;
    embedded_frame *f = frame_at(p, x, y, &lx, &ly);
    if(f && f->child)
    {
        page_wheel(f->child, lx, ly, delta_y);
        dirty_frame(p, f);
        return 1;
    }

    int need = 0;
    bool prevented = false;

    if(p->js && p->lex)
    {
        lxb_dom_node_t *target = p->over_node;
        if(!target) target = mini_ele::lexbor_document_node(p->lex);
        mini_ele::js_dispatch_wheel(p->js, target, x, y, delta_y, &prevented);
        if(rebuild_if_dirty(p)) need = 1;
    }

    if(prevented) return need;

    // Stage 9/10: First ask the litehtml -- is there an overflow container under the pointer that can eat this scroll?
    // Note: on_scroll() Unsame word: from point of point of point point of pointer
    // Is_v_scrollable (dy) The box. ** It's useless here on_scroll() **: It only goes back to the roller box
    // Placement, do not return elements; Phase 10 to send JS scroll events must have the element itself
    // (To reverse nodes). So you set your own hit test + v_scroll, behavior equals on_scroll.
    // 阶段9/10：先问 litehtml——指针下有没有"能吃掉这次滚动"的 overflow 容器。
    // 命中规则和 litehtml 的 document::on_scroll() 一字不差：从指针点出发找最内层
    // is_v_scrollable(dy) 的盒子。**这里没用 on_scroll() 的原因**：它只回被滚盒子的
    // placement，不回元素；阶段10 要给 JS 派发 scroll 事件，必须拿到元素本身
    // （才能反查节点）。所以自己调一次命中测试 + v_scroll，行为与 on_scroll 等价。
    {
        std::shared_ptr<render_item> root = p->doc->root_render();
        element::ptr                  hit_el;
        if(root)
        {
            hit_el = root->get_element_by_point(
                (pixel_t) x, (pixel_t) (y + p->scroll_y), (pixel_t) x, (pixel_t) y,
                [delta_y](const std::shared_ptr<render_item> &ri) -> bool {
                    return ri->is_v_scrollable((pixel_t) delta_y);
                });
        }
        if(hit_el)
        {
            pixel_t moved = hit_el->v_scroll((pixel_t) delta_y);
            if(moved != 0_px)
            {
                // The whole of the contents in the scrolled container is shifted, and the suspended elements are rejudged.
                // 滚动后容器里的内容整体位移，悬停元素要重判（与整页滚动同一条规矩）
                p->over_node = nullptr;
                lxb_dom_node_t *node = mini_ele::lexbor_node_for_element(p->map, hit_el.get());
                after_elem_scroll(p, hit_el, node);
                return 1;
            }
        }
    }

    if(page_scroll(p, delta_y)) need = 1;
    return need;
}

// - - Phase 12, Release 3: Single-line input box (value/ cursor/ edit) - - -
// ** There are no table modulars** (input/textatarea/select relevant.cpp)
// `<input>` It's just an ordinary box in its eyes. So here's the deal:
// • Value exists only in the sub-point of the text DOM - the layout, line change, cropping is left to the litehtml, the engine does not draw itself;
// :: Cursor subscript exists page: edit_caret and the cursor line is supplemented by a 2px vertical line (draw_edit_caret) by the engine at the drawing stage;
// · `input` The event is distributed here (blowing), `change` at"exit input frames and value changes";
// • Do not be a constituency, do not do IME, do not do many lines and do not use a password frame (all clearly drawn back).
// Cursor** does not flash**: blinking depends on a timer redrawing every 500 ms, which is in conflict with the saver caliber of"free and heavy."
// And the self-censorship will turn into a bunch of fake dirty areas. It's really left to phase 15.
// ---------------- 阶段12 第三片：单行输入框（值 / 光标 / 编辑） ----------------
// litehtml **没有任何表单元素类**（deps 下 input/textarea/select 相关的 .cpp 一个都没有），
// `<input>` 在它眼里就是个普通块盒。所以这里的取舍是：
// · value 只存在 DOM 的那个文本子节点里 —— 排版、换行、裁剪全交给 litehtml，引擎不自己画字；
// · 光标下标存在 page::edit_caret，光标线由引擎在绘制阶段补一条 2px 竖线（draw_edit_caret）；
// · `input` 事件在这里派发（冒泡），`change` 在"离开输入框且值变过"时派发；
// · 不做选区、不做 IME、不做多行、不做密码框的圆点（都明确划到后面）。
// 光标**不闪**：闪烁要靠定时器每 500ms 重画一次，与"空闲不重绘"的省电口径冲突，
// 而且自检里会变成一堆假脏区。真闪留给阶段15。
static bool node_is_input(lxb_dom_node_t *n)
{
    return n && (mini_ele::lexbor_node_tag_is(n, "input") || mini_ele::lexbor_node_tag_is(n, "textarea"));
}

// Stage 17 12: `contenteditable` also enters the editing chain. `contenteditable=""` / `true` / `plaintext-only`
// ; `false` does not count. The derivative `isContentEditable` hasn't done it yet.
// 阶段17 第十二片：`contenteditable` 也进编辑链。`contenteditable=""` / `true` / `plaintext-only`
// 都算可编辑（与浏览器一致）；`false` 不算。派生的 `isContentEditable` 还没做。
static bool node_is_contenteditable(lxb_dom_node_t *n)
{
    if(!n || !mini_ele::lexbor_node_is_element(n)) return false;
    std::string v;
    if(!mini_ele::lexbor_node_attr(n, "contenteditable", v)) return false;
    return v.empty() || v == "true" || v == "plaintext-only";
}

static bool node_is_editable(lxb_dom_node_t *n)
{
    return node_is_input(n) || node_is_contenteditable(n);
}

// Looking up for the most recent editorial element: it may be the element in the life itself or the text node/descendant within it.
// The limit is 12 layers of the ring (DOM trees are trees, and the normal 3-4 layers are at the top).
// 向上找最近的编辑元素：命中的可能是元素自己，也可能是它内部的文本节点/后代。
// 限 12 层防环（DOM 树是树，正常 3~4 层就到顶了）。
static lxb_dom_node_t *input_ancestor(lxb_dom_node_t *n)
{
    int guard = 0;
    for(lxb_dom_node_t *it = n; it && guard < 12; it = mini_ele::lexbor_node_parent(it), guard++)
        if(node_is_editable(it)) return it;
    return nullptr;
}

// The current value of the edit box (= DOM text). The non-editing element returns an empty string, which corresponds to the browser element.value.
// 编辑框当前的值（== DOM 文本）。非编辑元素返回空串，和浏览器 element.value 一致。
static std::string input_value(lxb_dom_node_t *n)
{
    std::string v;
    if(n && node_is_editable(n)) mini_ele::lexbor_node_text(n, v);
    return v;
}

static int caret_clamp(int caret, size_t len)
{
    if(caret < 0) return 0;
    if((size_t) caret > len) return (int) len;
    return caret;
}

// First tranche: UTF - 8 code points under mark - - - - -
// Cursor subscripts are** bytes offset** (inserted/deleted directly by std::streaming, least expensive),
// But the word"moved"and the word"reduced"had to go by the ** code**, otherwise the Chinese would have dropped only one third.
// JS What you see over there is ** code point subscript** -- the browser gives UTF -16 yards,
// Only the addition of the plane (emoji, etc.) is different, and the version is not processed and is written in R47.
// ---------------- 阶段16 第一片：UTF-8 码点下标 ----------------
// 光标下标是**字节偏移**（插入/删除都直接用 std::string 的字节偏移，最省事），
// 但"挪一格""删一个字符"必须按**码点**走，否则中文按一下退格只删掉三分之一个字。
// JS 那边（selectionStart/setSelectionRange）看到的是**码点下标**——浏览器给的是 UTF-16 码元，
// 只有增补平面（emoji 这类）两者才不同，这一版不处理，写进 R47。
static int u8_len(unsigned char c)
{
    if(c < 0x80) return 1;
    if((c & 0xE0) == 0xC0) return 2;
    if((c & 0xF0) == 0xE0) return 3;
    if((c & 0xF8) == 0xF0) return 4;
    // Unlawful start-up bytes press one. Go.
    // 非法起头字节按 1 走，宁可多删一个字节也不死循环
    return 1;
}

static size_t u8_next(const std::string &s, size_t i)
{
    if(i >= s.size()) return s.size();
    size_t n = i + (size_t) u8_len((unsigned char) s[i]);
    return n < s.size() ? n : s.size();
}

static size_t u8_prev(const std::string &s, size_t i)
{
    if(i == 0) return 0;
    size_t j = i - 1;
    while(j > 0 && ((unsigned char) s[j] & 0xC0) == 0x80) j--;
    return j;
}

static int u8_count(const std::string &s)
{
    int    n = 0;
    size_t i = 0;
    while(i < s.size())
    {
        i = u8_next(s, i);
        n++;
    }
    return n;
}

static size_t u8_byte_of_cp(const std::string &s, int cp)
{
    if(cp <= 0) return 0;
    size_t i = 0;
    while(i < s.size() && cp > 0)
    {
        i = u8_next(s, i);
        cp--;
    }
    return i;
}

static int u8_cp_of_byte(const std::string &s, size_t byte)
{
    if(byte > s.size()) byte = s.size();
    int    n = 0;
    size_t i = 0;
    while(i < byte)
    {
        i = u8_next(s, i);
        n++;
    }
    return n;
}

// Stage 17 12: Multi-line conversion (only by \n' cut, not by soft-line break - not available here).
// 阶段17 第十二片：多行的行列换算（只按 '\n' 切，不做软换行——litehtml 的换行位置这里拿不到）。
static size_t line_start_of(const std::string &s, size_t caret)
{
    if(caret > s.size()) caret = s.size();
    size_t p = s.rfind('\n', caret ? caret - 1 : 0);
    if(caret == 0) return 0;
    return (p == std::string::npos) ? 0 : p + 1;
}

static size_t line_end_of(const std::string &s, size_t caret)
{
    size_t p = s.find('\n', caret);
    return (p == std::string::npos) ? s.size() : p;
}

// How many yards (column number) there are in this row from the beginning of the row to the caret.
// 本行内从行首到 caret 有多少个码点（列号）。
static int line_column_of(const std::string &s, size_t caret)
{
    size_t start = line_start_of(s, caret);
    return u8_cp_of_byte(s, caret - start);
}

static size_t line_at_column(const std::string &s, size_t line_start, int col)
{
    size_t end = line_end_of(s, line_start);
    size_t i   = line_start;
    int    c   = 0;
    while(i < end && c < col)
    {
        i = u8_next(s, i);
        c++;
    }
    return i;
}

// The same row position as the previous/the next hard line. Return to the original caret without the previous/the next line.
// 上一个/下一个硬换行的同列位置。没有上一行/下一行就返回原 caret（浏览器也是这个行为）。
static size_t line_move_vertical(const std::string &s, size_t caret, int dir)
{
    int    col   = line_column_of(s, caret);
    size_t start = line_start_of(s, caret);
    if(dir < 0)
    {
        if(start == 0) return caret;
        size_t prev_start = line_start_of(s, start - 1);
        return line_at_column(s, prev_start, col);
    }
    size_t end = line_end_of(s, caret);
    if(end >= s.size()) return caret;
    return line_at_column(s, end + 1, col);
}

// - - - Phase 16 II: Selection (Occupation + Activity End) - - -
// Only one anchor (byte) is stored, and natural degradation occurs when the active end is reused edit_caret --"Shift expands and turns back."
// The external code points are converted only at the JS hook and test read-only interfaces.
// ---------------- 阶段16 第二片：选区（锚点 + 活动端） ----------------
// 只存一个锚点（字节下标），活动端复用 edit_caret —— "Shift 扩选后缩回原处"就自然退化。
// 起止都按**字节**，对外的码点换算只在 JS 钩子与测试只读接口里做。
static bool edit_sel_range(page *p, const std::string &val, size_t *lo, size_t *hi)
{
    if(!p || p->edit_sel_anchor < 0) return false;
    size_t caret  = (size_t) caret_clamp(p->edit_caret, val.size());
    size_t anchor = (size_t) caret_clamp(p->edit_sel_anchor, val.size());
    if(anchor == caret) return false;
    *lo = anchor < caret ? anchor : caret;
    *hi = anchor < caret ? caret : anchor;
    return true;
}

// The whole box of the input frame is painted dirty (document coordinates, visual mouth coordinates). The box is small and cheaper than two cursor positions.
// 把输入框的盒子整块标脏（文档坐标 → 视口坐标）。框很小，比算两次光标位置便宜。
static void dirty_edit_box(page *p)
{
    if(!p || !p->edit_node || !p->doc) return;
    litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, p->edit_node);
    if(!el) return;
    position box = el->get_placement();
    dirty_union_view(p, (int) box.x, (int) box.y - p->scroll_y, (int) (box.x + box.width),
                     (int) (box.y + box.height) - p->scroll_y);
}

// Focus into input box: read a copy of the value, put the cursor at the end (this is how the browser points empty; point places the value box by the click position).
// The path is changed directly in page_mouse_down edit_caret, not here.
// 焦点进入输入框：把值读进副本、光标放到末尾（浏览器点进空框是这样；点进有值的框按点击位置，
// 那条路径在 page_mouse_down 里直接改 edit_caret，不走这里）。
static void edit_begin(page *p, lxb_dom_node_t *node)
{
    if(!p || !node_is_editable(node)) return;
    p->edit_node    = node;
    p->edit_value   = input_value(node);
    p->edit_caret   = (int) p->edit_value.size();
    p->edit_changed = 0;
    p->edit_sel_anchor = -1;
    p->edit_preedit.clear();
    p->preedit_sel_start = p->preedit_sel_len = -1;
}

// Focus exit input box: Change when value changes (browser sends change before blur).
// 焦点离开输入框：值变过就派 change（浏览器在 blur 之前发 change）。
static void edit_end(page *p, lxb_dom_node_t *node)
{
    if(!p || !node || node != p->edit_node) return;
    if(p->edit_changed && p->js && node_is_input(node)) mini_ele::js_dispatch_simple(p->js, node, "change");
    // The cursor is the pixel of"engine complement"and the 2px vertical line will remain on the screen if the old frame is not dirty.
    // (Window State actually detected: Tab has been cut to the next box and the cursor is attached at the end of the old box).
    // 光标线是"引擎补画"的像素，离开时如果不把旧框标脏，那条 2px 竖线会留在屏幕上
    // （窗口态实测撞到：Tab 已切到下一个框，旧框末尾还挂着光标）。
    dirty_edit_box(p);
    p->edit_node    = nullptr;
    p->edit_changed = 0;
    p->edit_sel_anchor = -1;
    p->edit_preedit.clear();
    p->preedit_sel_start = p->preedit_sel_len = -1;

}

// Stage 17 12: Input constraints. `disabled` / `readonly` Prevent any changes (the cursor is still available, optional);
// `maxlength` Counted in ** code** (browsers press UTF -16 yards, emoji will be 1 less, the same boundary as self-start).
// 阶段17 第十二片：输入约束。`disabled` / `readonly` 阻止任何修改（光标仍可进、可选中）；
// `maxlength` 按**码点**计数（浏览器按 UTF-16 码元，emoji 会差 1，与 selectionStart 同一条边界）。
static bool edit_has_attr(lxb_dom_node_t *n, const char *name)
{
    std::string v;
    return n && mini_ele::lexbor_node_attr(n, name, v);
}

static bool edit_readonly(lxb_dom_node_t *n)
{
    return edit_has_attr(n, "disabled") || edit_has_attr(n, "readonly");
}

static int edit_maxlength(lxb_dom_node_t *n)
{
    std::string v;
    if(!n || !mini_ele::lexbor_node_attr(n, "maxlength", v) || v.empty()) return -1;
    int n2 = std::atoi(v.c_str());
    return n2 >= 0 ? n2 : -1;
}

// Will this insertion/ replacement exceed maxlength. Add is the"new number of points"and del is the"number of numbers deleted first."
// 这次插入 / 替换之后会不会超过 maxlength。add 是"新增的码点数"，del 是"先被删掉的码点数"。
static bool edit_over_max(lxb_dom_node_t *n, const std::string &val, size_t del, int add)
{
    int max = edit_maxlength(n);
    if(max < 0) return false;
    int after = u8_count(val) - (int) del + add;
    return after > max;
}

// Text measures: left of current box, top of first line text, high font line, font handle.
// Cursor, Selection, Click Droppoint, IME Cluster** It's all about the same number.
// In order to avoid copying padding/border/ font_metrics everywhere (the wrong copy is the error of 2px).
// 文本度量：content box 左边、首行文字的顶、字体行高、字体句柄。
// 光标、选区、点击落点、IME 组合串**四处都要同一套数**，所以抽成一个结构，
// 免得每处都抄一遍 padding/border/font_metrics（抄错一处就是 2px 的错位）。
struct edit_metrics
{
    bool               ok      = false;
    litehtml::uint_ptr font    = 0;
    int                content_x = 0;
    int                text_y    = 0;
    int                font_h    = 14;
};

static edit_metrics edit_box_metrics(page *p)
{
    edit_metrics m;
    if(!p || !p->doc || !p->edit_node || p->edit_node != p->focus_node) return m;
    litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, p->edit_node);
    if(!el || !p->cont) return m;

    const litehtml::css_properties &css = el->css();
    position                        box = el->get_placement();

    // Get_placement() To ** content box**
    // The border and the inner margin are both outside. There's been a double + padding, and the result is the entire cursor.
    // 8px to the right, the block falls in a blank on the right at the end of the text -- the ruler facing stage16b_mark only shows.
    // The content is"content box", so the next three lines will be"box"and no more border/pading.
    // get_placement() 给的是**内容盒**（litehtml 的 element::m_pos 在布局结束时已经是内容
    // 位置），边框与内边距都在外面。这里一度又加了一遍 border + padding，结果光标整体
    // 右偏 8px、选区块落在文字末尾右边的空白里——对着 stage16b_mark 的标尺才看出来。
    // 内容是"内容盒"，所以下面三行直接用 box，不再补 border/padding。

    int content_h = (int) box.height;
    int fh        = (int) css.get_font_metrics().height;
    if(fh <= 0) fh = (int) css.get_font_size();
    if(fh <= 0) fh = 14;

    m.font      = css.get_font();
    m.content_x = (int) box.x;
    std::string cur = input_value(p->edit_node);
    if(cur.find('\n') != std::string::npos)
        // Multiline: First line pasting top of content box, not one line vertically Medium
        // 多行：第一行贴内容盒顶部，不按单行垂直居中
        m.text_y = (int) box.y;
    else
        m.text_y = (int) box.y + (content_h > fh ? (content_h - fh) / 2 : 0);
    m.font_h    = fh;
    m.ok        = true;
    return m;
}

static int edit_text_w(page *p, litehtml::uint_ptr font, const std::string &s)
{
    return (font && p) ? (int) p->cont->text_width(s.c_str(), font) : 0;
}

// The position of the cursor line (** document coordinates**): left of current box + prefix text width, centered vertically.
// The font handles and measures are the litehtml.
// 光标线的位置（**文档坐标**）：content box 左边 + 前缀文本宽度，垂直居中。
// 字体句柄与度量都是 litehtml 自己算好的（element::css() 是公开的，R1 不碰源码）。
static bool edit_caret_rect(page *p, int *x, int *y, int *height)
{
    edit_metrics m = edit_box_metrics(p);
    if(!m.ok) return false;

    std::string val   = input_value(p->edit_node);
    int         caret = caret_clamp(p->edit_caret, val.size());

    size_t      line_start = line_start_of(val, (size_t) caret);
    int         line_no    = 0;
    for(size_t i = 0; i < line_start; i++) if(val[i] == '\n') line_no++;

    *x      = m.content_x + edit_text_w(p, m.font, val.substr(line_start, (size_t) caret - line_start));
    *y      = m.text_y + line_no * m.font_h;
    *height = m.font_h;
    return true;
}

// Click on the nearest code point boundary (subscript bytes). The approach is to measure the width of each prefix and take the smallest one of the |x-border x-rays.
// A single-line input box of up to dozens of characters, O(n2) text_width times, is not worth optimizing at this level;
// Instead, the word"extension of a character by mean"would be one or two words in the middle English.
// 点击 x → 最近的码点边界（字节下标）。做法是量每个前缀的宽度、取 |x - 边界x| 最小的那个。
// 单行输入框最多几十个字符，O(n²) 次 text_width 在这个量级上不值得优化；
// 换成"按平均字宽估一个字符"反而会在中英混排时偏一两个字。
static int edit_byte_at_x(page *p, lxb_dom_node_t *node, int doc_x)
{
    if(!p || !p->doc || !p->cont || !node) return -1;
    litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, node);
    if(!el) return -1;

    const litehtml::css_properties &css = el->css();
    litehtml::uint_ptr              font = css.get_font();
    position                        box  = el->get_placement();
    int content_x = (int) box.x + (int) css.get_borders().left.width.val() + (int) css.get_padding().left.val();

    std::string val    = input_value(node);
    int         best   = 0;
    int         best_d = 0x7FFFFFFF;

    size_t i = 0;
    while(true)
    {
        std::string prefix = val.substr(0, i);
        int         wx     = content_x + (font ? (int) p->cont->text_width(prefix.c_str(), font) : 0);
        int         d      = doc_x > wx ? doc_x - wx : wx - doc_x;
        if(d < best_d)
        {
            best_d = d;
            best   = (int) i;
        }
        if(i >= val.size()) break;
        i = u8_next(val, i);
    }
    return best;
}

// The base colour of the constituency. Pixels format 0x AABBGGRR (low byte R), take # A8D4FF light blue: compared to browser default
// The system is bright and light, and the black word is not covered by the white bottom (this project does not mix alpha, only selects the middle colour).
// 选区底色。像素格式 0xAABBGGRR（低字节 R），取 #A8D4FF 那种浅蓝：比浏览器默认的
// 系统高亮淡一档，压住白底又不会盖掉黑字（本工程不做 alpha 混合，只能挑个中间色）。
static void draw_edit_selection(page *p, render_ctx_t *ctx)
{
    edit_metrics m = edit_box_metrics(p);
    if(!ctx || !m.ok) return;

    std::string val = input_value(p->edit_node);
    size_t      lo = 0, hi = 0;
    if(!edit_sel_range(p, val, &lo, &hi)) return;

    int vy = m.text_y - p->scroll_y;
    if(vy + m.font_h < 0 || vy > p->height) return;

    int x1 = m.content_x + edit_text_w(p, m.font, val.substr(0, lo));
    int x2 = m.content_x + edit_text_w(p, m.font, val.substr(0, hi));
    if(x2 <= x1) return;
    render_fill_rect(ctx, x1, vy, x2 - x1, m.font_h, 0xFFFFD4A8u);

    // The background colour is painted above the text** (this version is not alpha mixed and cannot be inserted before the text)
    // So the covered part must be redrawn after it is finished, otherwise the selected word will disappear.
    // The view of the browser, Highlight Behind Words, is based on this step: the bottom colour + the same color at a time.
    // 底色铺在**文字之上**（这一版没有 alpha 混合，也没法在文字之前插一层），
    // 所以铺完必须把被盖住的这一段重新画一遍，否则选中的字会整段消失。
    // 浏览器"高亮在字后面"的观感靠的就是这一步：底色 + 一次同色重绘。
    if(m.font)
    {
        render_font_metrics fm{};
        render_font_get_metrics((render_font_t *) m.font, &fm);
        std::string sel = val.substr(lo, hi - lo);
        render_draw_text(ctx, (render_font_t *) m.font, sel.c_str(), x1, vy + fm.ascent, 0xFF37291Fu);
    }
}
// Refill cursor at the drawing stage: 2px vertical line. Only when the focus is on this input box.
// Stage 16: IME Combination string is also drawn here -- the body behind the cursor is covered with a white base (this version does not"right-hand");
// The combo string is underlined and the cursor is placed at the starting point of the constituency within the combo string. This spelling/selection is visible and the location is marked with real characters.
// Stage 16, 2nd: lay the base colour of the electoral district and draw the cursor, both pixels in the same set of measurements.
// 绘制阶段补光标：2px 竖线。只在"焦点正落在这个输入框"时画。
// 阶段16：IME 组合串也画在这里——光标处铺一层白底盖住后面的正文（这一版不做"文字右移"），
// 组合串带下划线，光标落在组合串内的选区起点上。这样拼音/候选字看得见，位置也贴着真实字符。
// 阶段16 第二片：先铺选区底色再画光标，两段像素都在同一套度量里算。
static void draw_edit_caret(page *p, render_ctx_t *ctx)
{
    if(!ctx) return;
    draw_edit_selection(p, ctx);

    int x = 0, y = 0, h = 0;
    if(!edit_caret_rect(p, &x, &y, &h)) return;
    int vy = y - p->scroll_y;
    if(vy + h < 0 || vy > p->height) return;

    if(!p->edit_preedit.empty())
    {
        render_font_t *f = nullptr;
        if(p->doc)
        {
            litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, p->edit_node);
            if(el) f = (render_font_t *) el->css().get_font();
        }
        int w = f ? (int) render_text_width(f, p->edit_preedit.c_str()) : 0;
        // The width of the pocket without a font handle
        // 没字体句柄时的兜底宽度
        if(w <= 0) w = (int) p->edit_preedit.size() * 8;

        render_fill_rect(ctx, x, vy, w + 4, h, 0xFFFFFFFFu);
        if(f)
        {
            render_font_metrics m{};
            render_font_get_metrics(f, &m);
            render_draw_text(ctx, f, p->edit_preedit.c_str(), x + 1, vy + m.ascent, 0xFF37291Fu);
        }
        // The underline color is #4A90E2
        // 下划线颜色为 #4A90E2
        render_fill_rect(ctx, x, vy + h - 1, w + 4, 1, 0xFFE2904Au);

        int cx = x;
        if(f && p->preedit_sel_start > 0 && (size_t) p->preedit_sel_start <= p->edit_preedit.size())
        {
            std::string pre = p->edit_preedit.substr(0, (size_t) p->preedit_sel_start);
            cx += (int) render_text_width(f, pre.c_str());
        }
        render_fill_rect(ctx, cx, vy, 2, h, 0xFF000000u);
        return;
    }

    render_fill_rect(ctx, x, vy, 2, h, 0xFF000000u);
}

// A default action for the input box** (this layer in the browser is done after the keydown distribution):
// Backspace/ Delete Delete** One-coded point**, Direction key and Home/End coded move cursor.
// Printable characters are still inserted from here, but the true characters** are TEXT_INPUT on** (see page_text_input weight) -
// Keys have only lowercase names (SDLK_Z always to"z"), Shift to capitalise TEXT_INPUT.
// Returns 1 indicating a change in value (the caller rebuilds the rendering tree accordingly). Ctrl/Alt/Meta combinations are not inserted (for shell shortcuts).
// 一个按键对输入框的**默认动作**（浏览器里这层在 keydown 派发完之后才做）：
// Backspace/Delete 删**一个码点**、方向键与 Home/End 按码点移光标。
// 可打印字符仍然从这里插一次，但**真正的字符以 TEXT_INPUT 为准**（见 page_text_input 的去重）——
// 按键那边只有"小写名字"（SDLK_Z 一律给 "z"），Shift 打大写要靠 TEXT_INPUT 纠正。
// 返回 1 表示值变了（调用方据此重建渲染树）。Ctrl/Alt/Meta 组合不插字（留给外壳快捷键）。
static int edit_apply_key(page *p, const char *key, int mods)
{
    if(!p || !p->edit_node || p->edit_node != p->focus_node || !key) return 0;

    std::string val   = input_value(p->edit_node);
    size_t      caret = (size_t) caret_clamp(p->edit_caret, val.size());
    bool        changed = false, moved = false;
    bool        shift   = (mods & 1) != 0;

    // Ctrl+A = All selected. It's not"plug-in,"so it's before the"Ctrl Group"lock;
    // The shell's own Ctrl+A is not useful (checking the entire text is the edit box's domain, which corresponds to the browser).
    // Ctrl+A = 全选。它不是"插字"，所以要在"Ctrl 组合一律放行给外壳"那道闸之前处理；
    // 外壳自己的 Ctrl+A 没用（选中全部文本是编辑框的地盘，和浏览器一致）。
    if((mods & 2) && !(mods & (4 | 8)) && (key[0] == 'a' || key[0] == 'A') && key[1] == '\0')
    {
        if(!val.empty() && (p->edit_sel_anchor != 0 || p->edit_caret != (int) val.size()))
        {
            p->edit_sel_anchor = 0;
            p->edit_caret      = (int) val.size();
            dirty_edit_box(p);
            // The value hasn't changed, but the picture has changed.
            // 值没变，但画面变了（选区要画出来）
            return 1;
        }
        return 0;
    }

    // The remaining Ctrl/ Alt/ Meta combination left to the shell shortcut (R28 cal.)
    // 其余 Ctrl/Alt/Meta 组合留给外壳快捷键（R28 口径）
    if(mods & (2 | 4 | 8)) return 0;

    size_t sel_lo = 0, sel_hi = 0;
    bool   has_sel = edit_sel_range(p, val, &sel_lo, &sel_hi);
    bool   can_edit = !edit_readonly(p->edit_node);
    bool   multiline = mini_ele::lexbor_node_tag_is(p->edit_node, "textarea") ||
                       node_is_contenteditable(p->edit_node);

    // Shift+Moving = amplifier: Stuck the anchor to the current cursor for the first time, followed by movement end and hand.
    // If you do not press Shift, you clear the anchor (as with the browser,"Leave hands and then click the direction keys to cancel the constituency.").
    // Shift+移动 = 扩选：第一次按下时把锚点钉在当前光标上，之后活动端跟手走。
    // 不按 Shift 移动则清掉锚点（和浏览器"松手后再点方向键就取消选区"一致）。
    if(shift && !has_sel && p->edit_sel_anchor < 0) p->edit_sel_anchor = (int) caret;

    if(std::strcmp(key, "Backspace") == 0)
    {
        if(!can_edit) return 0;
        if(has_sel)
        {
            val.erase(sel_lo, sel_hi - sel_lo);
            caret   = sel_lo;
            changed = true;
        } else if(caret > 0)
        {
            size_t prev = u8_prev(val, caret);
            val.erase(prev, caret - prev);
            caret   = prev;
            changed = true;
        }
    } else if(std::strcmp(key, "Delete") == 0)
    {
        if(!can_edit) return 0;
        if(has_sel)
        {
            val.erase(sel_lo, sel_hi - sel_lo);
            caret   = sel_lo;
            changed = true;
        } else if(caret < val.size())
        {
            size_t next = u8_next(val, caret);
            val.erase(caret, next - caret);
            changed = true;
        }
    } else if(std::strcmp(key, "ArrowLeft") == 0)
    {
        if(has_sel && !shift)
        {
            // Press the left button when there is a constituency: the cursor falls to the left of the constituency** (browser caliber)**, not to the left.
            // 有选区时按一下左键：光标落到选区**左端**（浏览器口径），不是左移一格
            caret = sel_lo;
            moved = true;
        } else if(caret > 0)
        {
            caret = u8_prev(val, caret);
            moved = true;
        }
    } else if(std::strcmp(key, "ArrowRight") == 0)
    {
        if(has_sel && !shift)
        {
            caret = sel_hi;
            moved = true;
        } else if(caret < val.size())
        {
            caret = u8_next(val, caret);
            moved = true;
        }
    } else if(std::strcmp(key, "ArrowUp") == 0 || std::strcmp(key, "ArrowDown") == 0)
    {
        if(multiline)
        {
            size_t target = line_move_vertical(val, caret, key[5] == 'U' ? -1 : 1);
            if(target != caret)
            {
                caret = target;
                moved = true;
            }
        }
    } else if(std::strcmp(key, "Home") == 0)
    {
        size_t target = multiline ? line_start_of(val, caret) : 0;
        if(caret != target)
        {
            caret = target;
            moved = true;
        }
    } else if(std::strcmp(key, "End") == 0)
    {
        size_t target = multiline ? line_end_of(val, caret) : val.size();
        if(caret != target)
        {
            caret = target;
            moved = true;
        }
    } else if(std::strcmp(key, "Enter") == 0)
    {
        if(multiline && can_edit)
        {
            size_t del = has_sel ? sel_hi - sel_lo : 0;
            if(!edit_over_max(p->edit_node, val, del, 1))
            {
                if(has_sel)
                {
                    val.erase(sel_lo, sel_hi - sel_lo);
                    caret = sel_lo;
                }
                val.insert(caret, 1, '\n');
                caret++;
                changed = true;
            }
        }
    } else if(std::strlen(key) == 1 && key[0] >= 0x20 && key[0] <= 0x7E)
    {
        if(!can_edit) return 0;
        size_t del = has_sel ? sel_hi - sel_lo : 0;
        if(edit_over_max(p->edit_node, val, del, 1)) return 0;
        if(has_sel)
        {
            // Typing = whole paragraph replaced when selection is available
            // 有选区时打字=替换整段
            val.erase(sel_lo, sel_hi - sel_lo);
            caret = sel_lo;
        }
        val.insert(caret, 1, key[0]);
        caret++;
        // Deduplicate text input events
        // 给 TEXT_INPUT 去重
        p->edit_key_char = (int) (unsigned char) key[0];
        changed          = true;
    }

    if(!changed && !moved) return 0;

    p->edit_caret = (int) caret;
    if(!shift) p->edit_sel_anchor = -1;
    // The old cursor/old constituency will have to be redrawn, and the whole frame will be the cheapest.
    // 旧光标/旧选区那一块也得重画，整框标脏最省事
    dirty_edit_box(p);

    if(!changed) return 0;

    p->edit_sel_anchor = -1;
    mini_ele::lexbor_node_set_text(p->edit_node, val.c_str(), val.size());
    p->edit_changed = 1;
    // Incoming text means composition has ended
    // 有字进来表示组合已结束
    p->edit_preedit.clear();
    p->preedit_sel_start = p->preedit_sel_len = -1;
    if(p->js)
    {
        js_mark_dirty(p->js);
        mini_ele::js_dispatch_simple(p->js, p->edit_node, "input");
    }
    return 1;
}

// Phase 16 First: insert a submitted text into the cursor ' s drop point (SDL_EVENT_TEXT_INPUT).
// This is the only channel ** that can insert non- ASCII : the letters in Chinese/emoji/ with soundmarks are entered from here DOM.
// See comment on edit_apply_key above to overrule: Keydown and TEXT_INPUT at the same time,
// When the key path has been inserted by the same character, this is only for"removing case to TEXT_INPUT characters".
// 阶段16 第一片：把一段已提交的文本插到光标处（SDL_EVENT_TEXT_INPUT 的落点）。
// 这是**唯一**能插非 ASCII 的通道：中文/emoji/带音标的字母都从这里进 DOM。
// 去重规则见上面 edit_apply_key 的注释：同一次按键会同时来 keydown 和 TEXT_INPUT，
// 按键路径已经插过同一个字符时，这里只负责"把大小写纠正成 TEXT_INPUT 给的字符"。
int page_text_input(page_t *p, const char *utf8)
{
    if(!p || !utf8 || !utf8[0]) return 0;
    if(p->active_frame && p->active_frame->child)
        return page_text_input(p->active_frame->child, utf8);
    // No control to edit: no answer
    // 没有可编辑控件：不接
    if(!p->edit_node || p->edit_node != p->focus_node) return 0;
    if(edit_readonly(p->edit_node)) return 0;

    std::string val   = input_value(p->edit_node);
    size_t      caret = (size_t) caret_clamp(p->edit_caret, val.size());
    std::string ins(utf8);
    bool        multiline = mini_ele::lexbor_node_tag_is(p->edit_node, "textarea") ||
                            node_is_contenteditable(p->edit_node);
    if(!multiline)
    {
        // When a single-line input box pastes a multi-line text, the browser drops the line change (not plugged in)
        // 单行输入框粘贴多行文本时，浏览器把换行丢掉（不是插进去）
        std::string flat;
        flat.reserve(ins.size());
        for(char ch : ins) if(ch != '\r' && ch != '\n') flat.push_back(ch);
        ins.swap(flat);
        if(ins.empty()) return 0;
    }

    int key_char = p->edit_key_char;
    p->edit_key_char = 0;
    if(key_char && ins.size() == 1 && key_char >= 0x20 && key_char <= 0x7E)
    {
        unsigned char kc = (unsigned char) key_char;
        unsigned char tc = (unsigned char) ins[0];
        unsigned char kl = (kc >= 'A' && kc <= 'Z') ? (unsigned char) (kc + 32) : kc;
        unsigned char tl = (tc >= 'A' && tc <= 'Z') ? (unsigned char) (tc + 32) : tc;
        if(kl == tl && caret > 0 && caret <= val.size() && (unsigned char) val[caret - 1] == kc)
        {
            if(kc == tc)
            {
                // Same character: The key is plugged in. Don't do it again.
                // 同一个字符：按键那边已经插好了，别再插一遍
                return 0;
            }
            // Case is different: replace in situ with a character of TEXT_INPUT and the same key is not assigned input
            // 只是大小写不同：就地换成 TEXT_INPUT 的字符，同一次按键不另派 input
            std::fprintf(stderr, "[ime] 按键给的是 '%c'，TEXT_INPUT 给的是 '%c' → 按后者纠正大小写\n", kc, tc);
            val[caret - 1] = (char) tc;
            mini_ele::lexbor_node_set_text(p->edit_node, val.c_str(), val.size());
            dirty_edit_box(p);
            if(p->js) js_mark_dirty(p->js);
            return 1;
        }
    }

    // Stage 16: When there is a constituency, the first thing entered is"to replace the selected section"(i.e. the browser).
    // This is the first step, and the insert falls on the gap after the deletion, along the same path as"Key type when there is a constituency."
    // 阶段16 第二片：有选区时，输入的第一件事是"把选中的那一段换掉"（浏览器即这样）。
    // 先做这一步再插，insert 落在删完之后的空档上，和"有选区时按键打字"同一条路子。
    size_t sel_lo = 0, sel_hi = 0;
    if(edit_sel_range(p, val, &sel_lo, &sel_hi))
    {
        val.erase(sel_lo, sel_hi - sel_lo);
        caret = sel_lo;
        p->edit_sel_anchor = -1;
    }

    if(edit_over_max(p->edit_node, val, 0, u8_count(ins))) return 0;
    val.insert(caret, ins);
    p->edit_caret = (int) (caret + ins.size());
    p->edit_sel_anchor = -1;
    // The post-submission combo string must disappear or the spelling will be hung on the field Lee.
    // 提交后组合串必须消失，否则拼音会一直挂在字段里
    p->edit_preedit.clear();
    p->preedit_sel_start = p->preedit_sel_len = -1;
    mini_ele::lexbor_node_set_text(p->edit_node, val.c_str(), val.size());
    dirty_edit_box(p);
    p->edit_changed = 1;
    if(p->js)
    {
        js_mark_dirty(p->js);
        mini_ele::js_dispatch_simple(p->js, p->edit_node, "input");
    }
    rebuild_if_dirty(p);
    return 1;
}

// IME Combining state: Only for displays,** do not write DOM ** (input is read input).
// SDL One for each combination of changes in content; at the time of submission, the system first opens an empty string and then opens TEXT_INPUT.
// IME 组合态：只记下来用于显示，**不写 DOM**（写进去 JS 的 input 里就会读到拼音）。
// SDL 每次组合内容变化都会来一条；提交时系统先发一条空串，再发 TEXT_INPUT。
int page_text_editing(page_t *p, const char *utf8, int sel_start, int sel_len)
{
    if(!p) return 0;
    if(p->active_frame && p->active_frame->child)
        return page_text_editing(p->active_frame->child, utf8, sel_start, sel_len);
    if(!p->edit_node || p->edit_node != p->focus_node) return 0;
    std::string t = utf8 ? utf8 : "";
    if(t == p->edit_preedit && sel_start == p->preedit_sel_start && sel_len == p->preedit_sel_len) return 0;

    p->edit_preedit       = t;
    p->preedit_sel_start  = sel_start;
    p->preedit_sel_len    = sel_len;
    if(!t.empty())
        std::fprintf(stderr, "[ime] 组合串 \"%s\"（选中 %d,%d）→ 画在光标处，不写 DOM\n", t.c_str(),
                     sel_start, sel_len);
    dirty_edit_box(p);
    return 1;
}

int page_editing(page_t *p)
{
    if(!p) return 0;
    if(p->active_frame && p->active_frame->child) return page_editing(p->active_frame->child);
    return (p->edit_node && p->edit_node == p->focus_node) ? 1 : 0;
}

int page_caret_rect(page_t *p, int *x, int *y, int *w, int *h)
{
    if(!p) return 0;
    if(p->active_frame && p->active_frame->child)
    {
        int cx = 0, cy = 0, cw = 0, ch = 0;
        if(!page_caret_rect(p->active_frame->child, &cx, &cy, &cw, &ch)) return 0;
        frame_box b;
        if(frame_box_for(p, p->active_frame, b))
        {
            cx += b.x;
            cy += b.y - p->scroll_y;
        }
        if(x) *x = cx;
        if(y) *y = cy;
        if(w) *w = cw;
        if(h) *h = ch;
        return 1;
    }
    int cx = 0, cy = 0, ch = 0;
    if(!edit_caret_rect(p, &cx, &cy, &ch)) return 0;
    if(x) *x = cx;
    // Document Coordinates → Visual mouth Coordinates (SDL for windows)
    // 文档坐标 → 视口坐标（SDL 要的是窗口坐标）
    if(y) *y = cy - p->scroll_y;
    if(w) *w = 2;
    if(h) *h = ch;
    return 1;
}

// Stage 16: Left button drag = active end of moving constituency** (no anchor).
// The main cycle moves it every time the left key is pressed (SDL_EVENT_MOTION state with left).
// The anchor was empty the first time it was dragged in, and it was nailed to the same meaning as the current cursor -- and the browser"the moment it was pressed is the anchor."
// Because the cursor has been set at the drop point.
// 阶段16 第二片：左键按住拖动 = 移动选区的**活动端**（锚点不动）。
// 主循环在"左键还压着"的每次鼠标移动里调它（SDL_EVENT_MOTION 的 state 带左键位）。
// 第一次拖进来时锚点还空着，就钉在当前光标上——和浏览器"按下那一刻就是锚点"同义，
// 因为按下那一下已经把光标定到落点了。
int page_mouse_drag(page_t *p, int x, int y)
{
    if(!p || !p->doc) return 0;
    if(p->scroll_frame)
    {
        frame_box b;
        if(!frame_box_for(p, p->scroll_frame, b)) return 0;
        return frame_scrollbar_drag_to(p, p->scroll_frame, y - (b.y - p->scroll_y), p->scroll_grab);
    }
    if(p->down_frame && p->down_frame->child)
    {
        frame_box b;
        if(!frame_box_for(p, p->down_frame, b)) return 0;
        int need = page_mouse_drag(p->down_frame->child, x - b.x, y - (b.y - p->scroll_y));
        dirty_frame(p, p->down_frame);
        return need;
    }
    (void) y;
    // Stage 68: Mousemove in drag. Priority for pressing nodes, emulation browser
    // Invisible pointer capture - canvas can also continue to receive the incident by dragging out the canvas.
    // 阶段68：拖动中也派发 mousemove。优先投给按下时的节点，模拟浏览器的
    // 隐式指针捕获——canvas 上按住拖出画布也能继续收到事件。
    lxb_dom_node_t *node = p->down_node ? p->down_node : hit_node(p, x, y, p->doc->get_over_element().get());
    bool moved = false;
    if(p->js && node) moved = mini_ele::js_dispatch(p->js, node, "mousemove", x, y, 0);

    if(!p->edit_node || p->edit_node != p->focus_node) return moved ? 1 : 0;

    int b = edit_byte_at_x(p, p->edit_node, x);
    if(b < 0) return moved ? 1 : 0;

    if(p->edit_sel_anchor < 0) p->edit_sel_anchor = p->edit_caret;
    if(b == p->edit_caret) return moved ? 1 : 0;

    p->edit_caret = b;
    dirty_edit_box(p);
    return 1;
}

// Test is read-only: the number of points in the current constituency (start < = end). No constituency/do not edit returns 0.
// 测试用只读：当前选区的码点区间（起 <= 止）。没有选区/不在编辑态返回 0。
int page_sel_cp(page_t *p, int *start, int *end)
{
    if(start) *start = 0;
    if(end) *end = 0;
    if(!p || !p->edit_node) return 0;

    std::string val = input_value(p->edit_node);
    size_t      lo = 0, hi = 0;
    if(!edit_sel_range(p, val, &lo, &hi)) return 0;

    if(start) *start = u8_cp_of_byte(val, lo);
    if(end) *end = u8_cp_of_byte(val, hi);
    return 1;
}

// Test with read-only: copy the original selection out (UTF -8] and return the bytes. No constituency returns 0.
// 测试用只读：把选区原文拷进 out（UTF-8），返回字节数。没有选区返回 0。
int page_sel_text(page_t *p, char *out, int cap)
{
    if(!p || !p->edit_node) return 0;

    std::string val = input_value(p->edit_node);
    size_t      lo = 0, hi = 0;
    if(!edit_sel_range(p, val, &lo, &hi)) return 0;

    int n = (int) (hi - lo);
    if(out && cap > 0)
    {
        int k = n > cap - 1 ? cap - 1 : n;
        std::memcpy(out, val.c_str() + lo, (size_t) k);
        out[k] = '\0';
    }
    return n;
}

// Stage 17 Film XV: Page-level Solid Text. This is the only time when the edit box does not have a constituency.
// 阶段17 第十五片：页面级 Selection 的纯文本。编辑框没有选区时才轮到它。
int page_selection_text(page_t *p, char *out, int cap)
{
    if(!p || !p->js) return 0;
    return mini_ele::js_selection_text(p->js, out, cap);
}

// - - - Phase 12, II: Focus Chain - - -
// Focus only on one pointer (page: focus_node), no stack, no sequence group, no inert.
// Blur (old) / focus (new),** not bubbles**.
// Re-aligning in the listening device focus() will cause synchronized re-entry: the browser sequences such calls into the event cycle, using g_focus_depth
// Blocked -- re-entry only to change the pointer, no more incidents, and avoid"focus other elements in the blur".
// The change of focus itself does not create a dirty area (engine does not draw a focus ring), which only comes from a model/ DOM modified by the listening device itself.
// ---------------- 阶段12 第二片：焦点链 ----------------
// 焦点只存一个指针（page::focus_node），没有栈、没有顺序组、没有 inert。
// 换焦点时派发 blur（旧的）/ focus（新的），**都不冒泡**。
// 监听器里再调 focus() 会造成同步重入：浏览器把这类调用排到事件循环里，这里用 g_focus_depth
// 挡住——重入那次只改指针、不再发事件，避免"blur 里 focus 别的元素"时事件套娃。
// 换焦点本身不产生脏区（引擎不画 focus 环），脏区只来自监听器自己改的样式/DOM。
static int g_focus_depth = 0;

static int page_focus_set(page *p, lxb_dom_node_t *node)
{
    if(!p || node == p->focus_node) return 0;

    lxb_dom_node_t *old = p->focus_node;
    p->focus_node       = node;

    // Stage 12, three: Edition follows the focus. Change sent before blur.
    // Also, ** will be edited when re-entry ** — although no event can occur, the pointer cannot remain on the old input box.
    // 阶段12 第三片：编辑态跟着焦点走。change 在 blur 之前发（浏览器顺序），
    // 而且**重入时也要换编辑态**——虽然发不了事件，指针不能留在旧输入框上。
    if(g_focus_depth > 0)
    {
        p->edit_node    = node_is_editable(node) ? node : nullptr;
        p->edit_changed = 0;
        if(p->edit_node)
        {
            p->edit_value = input_value(node);
            p->edit_caret = (int) p->edit_value.size();
        }
        return 1;
    }

    g_focus_depth++;
    edit_end(p, old);
    if(old && p->js) mini_ele::js_dispatch_focus(p->js, old, "blur");
    edit_begin(p, node);
    if(node && p->js) mini_ele::js_dispatch_focus(p->js, node, "focus");
    g_focus_depth--;
    return 1;
}

static lxb_dom_node_t *host_get_focus(void *user)
{
    page *p = static_cast<page *>(user);
    return p ? p->focus_node : nullptr;
}

static int host_set_focus(void *user, lxb_dom_node_t *node)
{
    return page_focus_set(static_cast<page *>(user), node);
}

// Stage 12, three: JS side element.value / selectionStart's two hooks.
// The true source of the value is always DOM the sub-node of the text, so set_value you have to change the DOM, dirty the cursor at the same time.
// 阶段12 第三片：JS 侧 element.value / selectionStart 的两个钩子。
// 值的真源永远是 DOM 文本子节点，所以 set_value 要同时改 DOM、置脏、夹光标。
static size_t host_get_value(void *user, lxb_dom_node_t *node, char *out, int cap)
{
    (void) user;
    if(!node || !node_is_input(node)) return 0;
    std::string v = input_value(node);
    // First step of a two-part reading: Just length
    // 两段式读取的第一步：只要长度
    if(cap <= 0) return v.size();
    if(!out) return 0;
    int n = (int) v.size();
    if(n > cap - 1) n = cap - 1;
    std::memcpy(out, v.c_str(), (size_t) n);
    out[n] = '\0';
    return (size_t) n;
}

static void host_set_value(void *user, lxb_dom_node_t *node, const char *text)
{
    page *p = static_cast<page *>(user);
    if(!p || !node || !node_is_input(node) || !text) return;

    std::string old = input_value(node);
    // Nothing's changed DOM before you're able to recreate a whole tree.
    // 没变就不动 DOM，免得白重建一整棵渲染树
    if(old == text) return;

    mini_ele::lexbor_node_set_text(node, text, std::strlen(text));
    int len = (int) std::strlen(text);
    if(node == p->edit_node)
    {
        // Clean up the cursor with the combo when the programmation value is given: the value is changed, the old cursor/old spelling is meaningless
        // 程序化赋值时把光标与组合态一起收拾干净：值都换了，旧光标/旧拼音没有意义
        p->edit_caret = caret_clamp(p->edit_caret, (size_t) len);
        p->edit_preedit.clear();
        p->preedit_sel_start = p->preedit_sel_len = -1;
        p->edit_key_char = 0;
        dirty_edit_box(p);
    }
    // The programmable value will also be rebuilt, otherwise the image will stop on the old text; but** no input event** (browsers of the same calibre).
    // 程序化赋值也要重建，否则画面停在旧文字上；但**不派 input 事件**（浏览器同口径）。
    if(p->js) js_mark_dirty(p->js);
}

static int host_get_caret(void *user, lxb_dom_node_t *node)
{
    page *p = static_cast<page *>(user);
    if(!p || !node) return -1;
    // Phase 16: Externally mark ** code points** (internally stored byte). One character in Chinese is 3 bytes,
    // The direct omission of the byte will fail to match the other side of the JS with the"a few more words."
    // 阶段16：对外给**码点下标**（内部存的是字节下标）。中文一个字符占 3 字节，
    // 直接漏字节会让 JS 侧的"还能打几个字"之类统统对不上。
    if(node == p->edit_node) return u8_cp_of_byte(input_value(node), (size_t) caret_clamp(p->edit_caret, input_value(node).size()));
    // Unedited: JS Layer by"end of value"
    // 不在编辑态：JS 层按"值末尾"处理
    return -1;
}

static void host_set_caret(void *user, lxb_dom_node_t *node, int caret)
{
    page *p = static_cast<page *>(user);
    if(!p || !node) return;
    if(node != p->edit_node)
    {
        // It's not editing the box: press the browser's caliber without focus, it's impossible to mark the light.
        // Directly ignored here, JS side will read"end of value"and will not change anything.
        // 没在编辑这个框：按浏览器口径先不抢焦点，只把光标记下来是做不到的（没有槽位）——
        // 这里直接忽略，JS 侧会读回"值末尾"，不会静默改坏别的东西。
        return;
    }
    std::string v = input_value(node);
    int         old       = p->edit_caret;
    p->edit_caret = (int) u8_byte_of_cp(v, caret < 0 ? 0 : caret);
    if(old != p->edit_caret) dirty_edit_box(p);
}

// Stage 16: Constituency hooks. Both ends convert to the caliber of the code point to JS (sictionStart/selectend).
// Finds byte boundary by code point when writing back. ** Not to return -1**: JS Layer will consider both ends the end of the value,
// It's consistent with the view of the browser that reads FieldStart when it doesn't come in.
// 阶段16 第二片：选区钩子。两端都换算成码点交给 JS（selectionStart/selectionEnd 的口径），
// 写回时按码点找字节边界。**不在编辑态的节点返回 -1**：JS 层会把两端都当成"值末尾"，
// 与"没点进来时读 selectionStart"的浏览器观感一致（真实浏览器给 0，这里沿用第一片的取舍）。
static int host_get_sel(void *user, lxb_dom_node_t *node, int *start, int *end)
{
    page *p = static_cast<page *>(user);
    if(!p || !node) return -1;
    if(node != p->edit_node)
    {
        // Unedited: Write-one at both ends, let the level know that this is not a constituency reading.
        // "Radio in 0"-- Stage 16, this is how the second piece reads t2.selectionStart to 0).
        // 不在编辑态：两端都写 -1，让 JS 层知道"这不是一条选区读数"（写 0 会被当成
        // "光标在 0" —— 阶段16 第二片就是这么把 t2.selectionStart 读成 0 的）。
        if(start) *start = -1;
        if(end) *end = -1;
        return -1;
    }

    std::string val = input_value(node);
    size_t      lo = 0, hi = 0;
    if(!edit_sel_range(p, val, &lo, &hi))
    {
        int cp = u8_cp_of_byte(val, (size_t) caret_clamp(p->edit_caret, val.size()));
        if(start) *start = cp;
        if(end) *end = cp;
        return 0;
    }
    if(start) *start = u8_cp_of_byte(val, lo);
    if(end) *end = u8_cp_of_byte(val, hi);
    return 1;
}

static void host_set_sel(void *user, lxb_dom_node_t *node, int start, int end)
{
    page *p = static_cast<page *>(user);
    if(!p || !node || node != p->edit_node) return;

    std::string val = input_value(node);
    if(start < 0) start = 0;
    if(end < 0) end = 0;

    size_t lo = u8_byte_of_cp(val, start);
    size_t hi = u8_byte_of_cp(val, end);
    if(lo > hi)
    {
        size_t t = lo;
        lo       = hi;
        hi       = t;
    }

    p->edit_caret      = (int) hi;
    p->edit_sel_anchor = (lo == hi) ? -1 : (int) lo;
    dirty_edit_box(p);
}

// Tab / Shift+Tab walk. In order of DOM elements of the document order of"can Tab"(see the bridge layer collect_tabbables,
// At the end of the first loop (the browser rotates above the address bar/ UI, only within the page - there is no focus control, no conflict).
// The current focus is not in the list (e.g. a blank or a focus element has been deleted): it starts from the first and reverses from the last.
// Tab / Shift+Tab 走一格。顺序取 DOM 文档顺序里"可 Tab"的元素（见桥接层的 collect_tabbables），
// 到头回绕（浏览器在地址栏/UI 上回绕，这里只在页面内回绕——外壳没有可聚焦控件，不冲突）。
// 当前焦点不在列表里（比如点了空白、或焦点元素被删了）时：正向从第一个开始、反向从最后一个开始。
int page_focus_step(page_t *p, int backwards)
{
    if(!p || !p->lex) return 0;
    if(p->active_frame && p->active_frame->child)
        return page_focus_step(p->active_frame->child, backwards);

    std::vector<lxb_dom_node_t *> list;
    mini_ele::lexbor_collect_tabbables(mini_ele::lexbor_document_node(p->lex), list);
    const size_t n = list.size();
    if(n == 0) return 0;

    size_t idx = n;
    for(size_t i = 0; i < n; i++)
        if(list[i] == p->focus_node)
        {
            idx = i;
            break;
        }

    size_t next = 0;
    if(idx == n)
        next = backwards ? n - 1 : 0;
    else
        next = backwards ? (idx + n - 1) % n : (idx + 1) % n;

    return page_focus_set(p, list[next]);
}

// Test is read-only: the id (`--selftest-js` of the current focus element check that Tab really moved) is used.
// 测试用只读：当前焦点元素的 id（`--selftest-js` 用它核对 Tab 真的挪了）。
int page_focus_id(page_t *p, char *out, int cap)
{
    if(!p || !out || cap <= 0) return 0;
    out[0] = 0;
    if(!p->focus_node) return 0;

    std::string id;
    if(!mini_ele::lexbor_node_attr(p->focus_node, "id", id)) return 0;
    std::snprintf(out, (size_t) cap, "%s", id.c_str());
    return 1;
}

// Stage 12: Keyboard. Event Target taken `p->focus_node` (second series maintained by focus chain) without a vote to document root
// The listening device on the document will certainly be received, and the listening device on the elements will be received by bubbles. Reconverted to DOM and rebuilt.
// Returns 1 which indicates the need to repaint. Tab did not get preeventDefaault to take a focus here (see below).
// Note: The shell's own shortcut (F5/Ctrl+O / Ctrl+Q) is in main.c ** before ** page processing,
// Page preventDefault cannot stop them (on the side of the browser's Web Page Can't Stop Browser Shortcut).
// 阶段12：键盘。事件目标取 `p->focus_node`（第二片起由焦点链维护），没有就投给 document 根
// ——document 上的监听器一定会收到，元素上的监听器靠冒泡收到。回调改了 DOM 就重建（脏区由 diff 决定），
// 返回 1 表示需要重绘。Tab 没被 preventDefault 时在这里走一格焦点（见下）。
// 注意：外壳自己的快捷键（F5 / Ctrl+O / Ctrl+Q）在 main.c 里**先于**页面处理，
// 页面 preventDefault 拦不住它们（与浏览器里"网页拦不住浏览器快捷键"同侧）。
int page_key(page_t *p, int down, const char *key, int key_code, int mods, int repeat, int *prevented_out)
{
    if(!p || !key) return 0;
    if(p->active_frame && p->active_frame->child)
        return page_key(p->active_frame->child, down, key, key_code, mods, repeat, prevented_out);
    if(!p->js || !p->lex) return 0;

    lxb_dom_node_t *target = p->focus_node;
    if(!target) target = mini_ele::lexbor_document_node(p->lex);

    mini_ele::js_key_event info;
    info.key      = key;
    info.key_code = key_code;
    info.mods     = mods;
    info.repeat   = repeat;

    bool prevented = false;
    mini_ele::js_dispatch_key(p->js, target, down, &info, &prevented);
    if(prevented_out) *prevented_out = prevented ? 1 : 0;

    // Stage 12: Tab takes focus. Browser syntax - page preventDefault does not go.
    // This post is part of our special coverage Global Voices 2011. Shift bit = 1.
    // 阶段12 第二片：Tab 走焦点。浏览器语义——页面 preventDefault 了就不走。
    // 只认 keydown（keyup 上的 Tab 不挪焦点）。Shift 位 = 1 时反向。
    int stepped = 0;
    if(down && !prevented && std::strcmp(key, "Tab") == 0) stepped = page_focus_step(p, (mods & 1) ? 1 : 0);

    // Stage 12, three: When focus is on `<input>`, the default action"insert/delegate/mover cursor"is executed after the keydown dispatch
    // — in the same order as the browser (page can be stopped first). Keyup does not do action, or press key to delete two words at a time.
    // 阶段12 第三片：焦点落在 `<input>` 上时，keydown 派发完之后执行"插入/删除/移光标"的默认动作
    // ——顺序与浏览器一致（页面能先 preventDefault 拦掉）。keyup 不做动作，否则一次按键删两个字。
    int edited = 0;
    if(down && !prevented && p->edit_node) edited = edit_apply_key(p, key, mods);

    int need = 0;
    if(rebuild_if_dirty(p)) need = 1;
    return (need > 0 || edited > 0) ? 1 : stepped;
}

// Stage 7: Timer per frame (setTimeout / rest).
// Return 1 indicates that the call has been changed DOM and the rendering tree has been re-established; phase 8 dirty areas are determined by diff and are no longer full screens.
// 阶段7：每帧推一次定时器（setTimeout / requestAnimationFrame）。
// 返回 1 表示回调改了 DOM、已经重建渲染树；阶段8 起脏区由 diff 决定，不再是整屏。
int page_tick(page_t *p, double now_ms)
{
    if(!p) return 0;
    int need = 0;
    bool msg  = false;

    // Stage 49: Discard the page's cross-reference message, then push the page timer, and then reverse the frame.
    // Message queues only on the page level, JS floors do not directly change another readm.
    // 阶段49：先排空本页的跨帧消息，再推本页定时器，最后递归子帧。
    // 消息队列只在页面层，JS 层不直接改另一个 realm。
    for(int i = 0; i < 64 && !p->inbox.empty(); ++i)
    {
        frame_message m = std::move(p->inbox.front());
        p->inbox.erase(p->inbox.begin());
        if(p->js)
        {
            mini_ele::js_deliver_frame_message(p->js, m.json.c_str(), m.origin.c_str(), m.source_id.c_str());
            // Not here. js_take_dirty : It'll clear out the dirty tags later.
            // I can't get it, but I can't get it. Give it back to consumption.
            // 不能在这里 js_take_dirty：它会把脏标记清掉，稍后 rebuild_if_dirty 再取就
            // 拿不到，跨帧消息里改的 DOM 永远不会重建（阶段49 实测）。交给 rebuild 去消费。
            p->dirty = 1;
            need = 1;
            msg  = true;
        }
    }

    if(p->js)
    {
        // Stage 16: Keys to remark only makes sense in"one key at a time". TEXT_INPUT In the same series of events as Keydown,
        // The next frame is not consumed or expired - the following input method characters are erroneously swallowed.
        // 阶段16：按键去重标记只在"一次按键"内有意义。TEXT_INPUT 与 keydown 总在同一批事件里，
        // 到下一帧还没被消费掉就是过期的——留着会误吞掉后面的输入法字符。
        p->edit_key_char = 0;
        // Phase 24 Diagnosis: Script execution in a tick for up to six seconds, exceeding QuickJS by abnormal interruption,
        // In the event that the process is closed, it can only wait for outside killing (WEBGLANCE_DIAG if the business is empty).
        // 阶段24 诊断：一次 tick 里的脚本执行最多给 6 秒，超了由 QuickJS 抛异常中断，
        // 免得整进程挂死只能等外部杀（WEBGLANCE_DIAG 没开时这行是空操作）。
        mini_ele::js_diag_arm(6000.0);
        bool ran = mini_ele::js_tick(p->js, now_ms) > 0;
        // Stage 14: Scripts don't run and see canvass -- pages can be drawn somewhere else (e.g. after load).
        // Or the canvas changed when the previous frame was pasted) left canvas_pending. returns 1 at this time to repaint the caller;
        // Whether or not to recreate the retrofitting tree is still up to the dirty to decide (rebuild_if_dirty per se).
        // 阶段14：脚本没跑也要看画布——页面可能在别处（比如 load 之后的一次绘制、
        // 或者上一帧贴图时画布又变了）留下 canvas_pending。这时返回 1 让调用方重绘；
        // 真正要不要重建渲染树仍由 dirty 说了算（rebuild_if_dirty 里自己判断）。
        if(ran || msg || p->canvas_pending)
        {
            // Phase 17: Stop using p->dirty as a precondition for reconstruction. React/Ant 's DOM
            // Submit occurs in microtask/timer, `js_tick` p->dirty may still be 0, and JS side
            // "Dirty is standing up; the p->dirty block will starve this reconstruction, and the page stops on the old rendering tree.
            // Buttons/cards that are then measured are all zero and clicks are missed. A few more rounds to rebuild itself.
            // It also triggers the next micro-missions, which can land, and the ceiling prevents the page from provoking.
            // 阶段17 第十七片：不要再拿 p->dirty（重绘脏区）当重建前提。React/Ant 的 DOM
            // 提交发生在微任务/定时器里，`js_tick` 跑完时 p->dirty 可能还是 0，而 JS 侧
            // dirty 已经立起来了；用 p->dirty 挡一道就会把这次重建饿掉，页面停在旧渲染树，
            // 之后量到的按钮/卡片几何全是 0、点击也命中不到。多跑几轮是为了让「重建本身
            // 又触发了下一批微任务」也能落地，上限防止页面自激。
            for(int i = 0; i < 4 && rebuild_if_dirty(p); i++) need = 1;
            if(p->canvas_pending) need = 1;
        }
        else
        {
            // Stage 50: Host `webglance_eval` directly modified DOM JS The side-dirty mark has been raised,
            // But this moment does not necessarily have a timer running, `js_tick` could return 0. We can't let the dynamics add or delete.
            // Iframe waits until the next script activity becomes effective, so go again here; zero cost when dirty tags are not available.
            // 阶段50：宿主 `webglance_eval` 直接改 DOM 时 JS 侧脏标记已经立起来，
            // 但这一刻不一定有定时器在跑，`js_tick` 可能返回 0。不能让动态增删
            // iframe 等到下一次脚本活动才生效，所以这里再探一次；无脏标记时零成本。
            if(rebuild_if_dirty(p)) need = 1;
        }
    }

    for(auto &f : p->frames)
        if(f->child && page_tick(f->child, now_ms))
        {
            dirty_frame(p, f.get());
            need = 1;
        }
    return need;
}

// Phase 7: Test with a read-only interface - take textContent of an id element.
// Only for self-censorship (`--selftest-js`), the product path does not depend on it.
// 阶段7：测试用只读接口——取某个 id 元素的 textContent。
// 只给自检用（`--selftest-js`），产品路径不依赖它。
int page_element_text(page_t *p, const char *id, char *out, int cap)
{
    if(!p || !p->js || !id || !out || cap <= 0) return 0;
    return mini_ele::js_text_of(p->js, id, out, cap) ? 1 : 0;
}

int page_cursor(page_t *p)
{
    if(!p || !p->cont) return 0;
    const std::string &c = p->cont->cursor;
    if(c == "pointer") return 1;
    if(c == "text") return 2;
    return 0;
}

// Diagnosis: QuickJS Current occupancy of the dispenser (a line for each 200 frame in --curn).
// The product path is not aligned, and the only reason it exists is to split memory growth into JS stacks and C++ sides.
// 诊断用：QuickJS 分配器当前占用（--churn 里每 200 帧打一行）。
// 产品路径不调，存在的唯一理由是"把内存增长分成 JS 堆与 C++ 侧两半"。
size_t page_js_memory(page_t *p)
{
    if(!p || !p->js) return 0;
    return mini_ele::js_memory_bytes(p->js);
}

int page_eval(page_t *p, const char *code, char *out, int out_cap, char *err, int err_cap)
{
    if(!p || !p->js || !code || !code[0])
    {
        if(err && err_cap > 0) std::snprintf(err, (size_t) err_cap, "page or script is empty");
        return -1;
    }
    return mini_ele::js_eval_global_capture(p->js, code, std::strlen(code), "host-eval", out, out_cap, err, err_cap)
           ? 0
           : -1;
}

int page_console_count(page_t *p)
{
    if(!p || !p->js) return 0;
    return mini_ele::js_console_count(p->js);
}

int page_console_line(page_t *p, int idx, char *out, int cap, int *level)
{
    if(!p || !p->js) return 0;
    return mini_ele::js_console_line(p->js, idx, out, cap, level);
}

void page_console_clear(page_t *p)
{
    if(p && p->js) mini_ele::js_console_clear(p->js);
}

void page_console_push(page_t *p, const char *text, int level)
{
    if(p && p->js) mini_ele::js_console_push(p->js, level, text);
}

unsigned page_console_version(page_t *p)
{
    return (p && p->js) ? mini_ele::js_console_version(p->js) : 0;
}

// Phase 24: Eruda DevTools
// Form: ** Inert injection**. Page loading without touching it, press F12 (or --devtools) for the first time to embed eruda.js
// Seek value to the whole page, then init; then press F12 to only show() / hide().
// Why inert: Eruda built itself a panel tree with hundreds of nodes and ran MutationObserver;
// No one should have paid for the page DevTools (open speed, memory, and press the engine for an extra interface).
// Known boundary (written in ADMISSION : eruda relies on API CSS.supports all false,
// Screen is a failure of connection by visual approximation, WebSocket -- it's honest downgrading, the panel itself is available.
// ---------------------------------------------------------------- 阶段24：Eruda DevTools
// 形态：**惰性注入**。页面加载时不碰它，第一次按 F12（或 --devtools）才把内嵌的 eruda.js
// 求值进页面全局，然后 init；之后再按 F12 只调 show()/hide()。
// 为什么惰性：eruda 自身要建一棵几百节点的面板树，还要跑 MutationObserver；
// 没人要 DevTools 的页面不该付这笔钱（打开速度、内存、以及给引擎多压一处兼容面）。
// 已知边界（写进 ADMISSION）：eruda 依赖的 API 里 CSS.supports 一律 false、
// screen 以视口近似、WebSocket 连接即失败——都是诚实降级，面板本身可用。
static bool devtools_eval(page_t *p, const char *code, const char *name)
{
    return mini_ele::js_eval_global(p->js, code, std::strlen(code), name);
}

// Put eruda.js in the page and init. Returns true successfully (the panel is showing).
// 把 eruda.js 注入页面并 init。成功返回 true（此时面板已 show）。
static bool devtools_inject(page_t *p)
{
    if(!p || !p->js || p->degraded) return false;
    size_t               len = 0;
    const unsigned char *src = mini_ele::eruda_js_bytes(&len);
    if(!src || len == 0)
    {
        std::fprintf(stderr, "[devtools] 内嵌 eruda.js 为空，DevTools 不可用\n");
        return false;
    }
    if(!mini_ele::js_eval_global(p->js, reinterpret_cast<const char *>(src), len, "vendor/eruda.js"))
    {
        std::fprintf(stderr, "[devtools] eruda.js 求值失败，DevTools 不可用\n");
        return false;
    }
    // DisplaySize Visible to 80:eruda will read back the old values from localStorage ['eruda-dev-tools'].
    // Early probes have written displaySize:0, and dirty values allow panel heights to count as 0 (stage 24 detour).
    // displaySize 显式给 80：eruda 的配置会从 localStorage['eruda-dev-tools'] 读回旧值，
    // 早期探针往里写过 displaySize:0，脏值会让面板高度算成 0（阶段24 排障踩过）。
    static const char kInit[] =
        "(function(){"
        "if(typeof eruda==='undefined'||!eruda)return;"
        "try{eruda.init({defaults:{displaySize:80}});eruda.show();}catch(e){console.error('[devtools] '+e);}"
        "})();";
    if(!devtools_eval(p, kInit, "<devtools-init>"))
    {
        std::fprintf(stderr, "[devtools] eruda.init 失败，DevTools 不可用\n");
        return false;
    }
    p->devtools_injected = 1;
    p->devtools_visible  = 1;
    // Init will build a tree, run away from reconstruction, before the caller gets to the frame"The Panel's Not Rendering Tree."
    // init 会一口气建树，这里先把重建跑掉，免得调用方拿到"面板还没进渲染树"的一帧。
    for(int i = 0; i < 4 && rebuild_if_dirty(p); i++) { }
    page_invalidate(p);
    std::fprintf(stderr, "[devtools] eruda 已注入（%zu 字节）\n", len);
    return true;
}

int page_devtools_toggle(page_t *p)
{
    if(!p) return 0;
    // For the first time, press F12 for injection only: the internal init + show has passed.
    // There's no time to flip over here.
    // 第一次按 F12 只负责注入：inject 内部已经 init + show 过了，
    // 这里不能再翻一次状态（否则"按 F12 打开"实际执行成 show 再 hide，面板一闪就收起来）。
    if(!p->devtools_injected)
    {
        if(!devtools_inject(p)) return 0;
        return p->devtools_visible;
    }
    p->devtools_visible = !p->devtools_visible;
    static const char kShow[] = "(function(){if(window.eruda){eruda.show();}})();";
    static const char kHide[] = "(function(){if(window.eruda){eruda.hide();}})();";
    devtools_eval(p, p->devtools_visible ? kShow : kHide, "<devtools-toggle>");
    for(int i = 0; i < 4 && rebuild_if_dirty(p); i++) { }
    page_invalidate(p);
    std::fprintf(stderr, "[devtools] Eruda 面板 %s\n", p->devtools_visible ? "打开" : "关闭");
    return p->devtools_visible;
}

int page_devtools_show(page_t *p)
{
    if(!p) return 0;
    if(!p->devtools_injected && !devtools_inject(p)) return 0;
    if(!p->devtools_visible)
    {
        p->devtools_visible = 1;
        devtools_eval(p, "(function(){if(window.eruda){eruda.show();}})();", "<devtools-show>");
        for(int i = 0; i < 4 && rebuild_if_dirty(p); i++) { }
        page_invalidate(p);
    }
    return p->devtools_visible;
}

int page_devtools_hide(page_t *p)
{
    if(!p || !p->devtools_injected || !p->devtools_visible) return 0;
    p->devtools_visible = 0;
    devtools_eval(p, "(function(){if(window.eruda){eruda.hide();}})();", "<devtools-hide>");
    for(int i = 0; i < 4 && rebuild_if_dirty(p); i++) { }
    page_invalidate(p);
    return p->devtools_visible;
}

// Diagnosis: Do not do any JS /incident, pure"build tree + render + throw old tree"repeats N times.
// It is used to separate the costs of the re-establishment chain from JS, diff, and to map the total amount.
// 诊断用：不做任何 JS/事件，纯粹"建树 + render + 丢旧树"重复 N 次。
// 用来把重建链的成本和 JS、diff、绘制彻底分开量。
int page_rebuild_bench(page_t *p, int n)
{
    if(!p || !p->lex || !p->cont) return 0;
    for(int i = 0; i < n; ++i)
    {
        litehtml::document::ptr d =
            mini_ele::lexbor_build_document(p->lex, p->cont, litehtml::master_css, {}, &p->map,
                                            p->cont->base_dir, p->internal_head_styles);
        if(!d) return i;
        // The old one fell here.
        // 旧的在这里掉 refcount
        p->doc = d;
        p->doc->render((pixel_t) p->width);
    }
    return n;
}

// Diagnosis: no more than render, version as above
// 诊断用：只建树不 render，版本同上
int page_build_only_bench(page_t *p, int n)
{
    if(!p || !p->lex || !p->cont) return 0;
    for(int i = 0; i < n; ++i)
    {
        litehtml::document::ptr d =
            mini_ele::lexbor_build_document(p->lex, p->cont, litehtml::master_css, {}, &p->map,
                                            p->cont->base_dir, p->internal_head_styles);
        if(!d) return i;
        p->doc = d;
    }
    return n;
}

size_t page_element_count(page_t *p)
{
    if(!p) return 0;
    return p->map.size();
}

// R18: The script and event are not available after Lexbor has failed to resolve back gumbo. On the top of the picture, a hint was drawn.
// Let's see,"It's a downgrade mode"instead of"do not move"as an event system bug.
// Draws a hint on top of the document, without participating in layout and hit test (fixed position, without rolling).
// R18：Lexbor 解析失败回退 gumbo 后，脚本与事件都不可用。画面顶部画一条提示条，
// 让人一眼看出"这是降级模式"，而不是把"点不动"当成事件系统的 bug。
// 提示条画在文档之上、不参与布局与命中测试（位置固定，不随滚动移动）。
static void draw_degraded_banner(page *p, render_ctx_t *ctx, int width)
{
    if(!p || !p->degraded || !ctx || !p->cont) return;

    const int h = 30;
    render_fill_rect(ctx, 0, 0, width, h, MKE_RGB(0xB0, 0x4A, 0x00));

    render_font_t *f = p->cont->font_for("Microsoft YaHei", 13, 0);
    if(!f) return;

    render_font_metrics m;
    render_font_get_metrics(f, &m);
    int baseline = (h - m.height) / 2 + m.ascent;
    if(baseline < m.ascent) baseline = m.ascent;
    render_draw_text(ctx, f, "降级模式：Lexbor 解析失败，已回退 gumbo 解析器，脚本与事件不可用", 10, baseline,
                     0xFFFFFFFFu);
}

// Stage 14: Post each canvas current bitmap back to the page.
// The order is after doc->draw, before editing cursors and downgrades: The canvas is part of the content.
// The cursor and the tipboard must be on it. The coordinates are the scrolling deviation (and draw_edit_caret caliber) of the document coordinates.
// Pixmap press version laziness (canvas_pixels internal cache) so unchanged canvass will not be repeated get_image_data.
// 阶段14：把每个 canvas 的当前位图贴回页面。
// 顺序放在 doc->draw 之后、编辑光标与降级条之前：画布是内容的一部分，
// 光标和提示条必须压在它上面。坐标是文档坐标减滚动偏移（和 draw_edit_caret 同口径）。
// 位图按 version 懒读（canvas_pixels 内部缓存），所以没有变化的画布不会重复 get_image_data。
static void draw_canvases(page *p, render_ctx_t *ctx)
{
    if(!p || !p->doc || !ctx || !p->lex) return;

    const int n = mini_ele::canvas_count();
    if(n)    for(int i = 0; i < n; ++i)
    {
        lxb_dom_node_t        *cnode = nullptr;
        mini_ele::canvas_entry *e     = mini_ele::canvas_at((size_t) i, &cnode);
        if(!e || !cnode)
        {
            continue;
        }
        if(e->doc != p->lex)
        {
            continue;
        }

        litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, cnode);
        if(!el)
        {
            continue;
        }
        std::shared_ptr<render_item> ri = el->get_render_item();
        if(!ri)
        {
            continue;
        }

        // Use get_placement() (document coordinates) instead of pos() :litehtml for elements without internal boxes
        // (canvas transforms into a normal box) pos() Turning back is"the position of the previous box"and three canvass will get the same Group
        // Coordinates (measured 1,23). get_placement() is the absolute location, and the element geometry is the same source in the API element offsetLeft/Top.
        // 用 get_placement()（文档坐标）而不是 pos()：litehtml 对没有内部盒子的元素
        // （canvas 退化成普通块盒）pos() 交回的是"上一个盒子的位置"，三块画布会拿到同一组
        // 坐标（实测 1,23）。get_placement() 是绝对位置，和元素几何 API 里 offsetLeft/Top 同源。
        const position &box = ri->get_placement();
        if((float) box.width <= 0.0f || (float) box.height <= 0.0f)
        {
            continue;
        }

        int                  sw = 0, sh = 0;
        const unsigned char *sp = mini_ele::canvas_pixels(e, &sw, &sh);
        if(!sp)
        {
            continue;
        }

        render_blit_rgba(ctx, sp, sw, sh, (int) box.x, (int) box.y - p->scroll_y, (int) box.width,
                         (int) box.height, el->css().get_effective_opacity());
    }
}
// Stage 17 Film 26: Inline SVG icon.
// Lithtml does not draw `<svg>`, Element Plus/Pure-admin's menus, bullet windows closed, arrows pulled down.
// Inline path. Here re-sequencing the subtree into a separate section SVG, handed over to the nanosvg raster, then press
// The element 's own placement back to the canvas. Only commit to a subset of icons: path fill / viewbox / transform /
// The text is not included in the commitment.
// 阶段17 第二十六片：内联 SVG 图标。
// litehtml 不画 `<svg>`，Element Plus / pure-admin 的菜单、弹窗关闭、下拉箭头都是
// 内联 path。这里把 DOM 子树重新序列化成一段独立 SVG，交给 nanosvg 光栅化，再按
// 元素自己的 placement 贴回画布。只承诺图标子集：path 填充 / viewBox / transform /
// currentColor；渐变、clipPath、mask、SVG 文本不在承诺内。
static void svg_append_escaped(std::string &out, const char *s, size_t n)
{
    for(size_t i = 0; i < n; ++i)
    {
        switch(s[i])
        {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default: out += s[i];
        }
    }
}

static bool svg_skip_attr(const std::string &name)
{
    if(name == "class" || name == "id" || name == "style" || name == "role" || name == "tabindex" ||
       name == "focusable" || name == "xmlns" || name == "version" || name == "href" || name == "xlink:href")
        return true;
    return name.size() >= 5 && (name.compare(0, 5, "aria-") == 0 || name.compare(0, 5, "data-") == 0);
}

static void svg_serialize_node(page *p, lxb_dom_node_t *node, std::string &out, const std::string &color,
                               int depth);

static void svg_serialize_children(page *p, lxb_dom_node_t *node, std::string &out, const std::string &color,
                                   int depth)
{
    for(lxb_dom_node_t *child = node ? node->first_child : nullptr; child && depth < 12; child = child->next)
        svg_serialize_node(p, child, out, color, depth + 1);
}

static void svg_serialize_node(page *p, lxb_dom_node_t *node, std::string &out, const std::string &color,
                               int depth)
{
    if(!node || depth > 12) return;
    if(node->type == LXB_DOM_NODE_TYPE_TEXT || node->type == LXB_DOM_NODE_TYPE_CDATA_SECTION)
    {
        lxb_dom_character_data_t *d = lxb_dom_interface_character_data(node);
        // Icon does not contain meaningful text nodes, skips no-turn expenses
        // 图标不含有意义的文本节点，跳过免转义开销
        return;
    }
    if(node->type != LXB_DOM_NODE_TYPE_ELEMENT) return;

    lxb_dom_element_t *element = lxb_dom_interface_element(node);
    size_t             name_len = 0;
    const unsigned char        *name     = lxb_dom_element_local_name(element, &name_len);
    if(!name || name_len == 0) return;
    std::string tag((const char *) name, name_len);
    if(tag == "script" || tag == "style" || tag == "defs" || tag == "symbol" || tag == "clipPath" || tag == "mask")
        return;

    // `<use href="#id">` : Press the id in DOM to find the target, expand the target subtree. It's common in icons and elves.
    // `<use href="#id">`：按 DOM 里的 id 找目标，展开目标子树。图标精灵常见这种写法。
    if(tag == "use")
    {
        const char *href = nullptr;
        for(lxb_dom_attr_t *attr = lxb_dom_element_first_attribute(element); attr && !href;
            attr                = lxb_dom_element_next_attribute(attr))
        {
            size_t            an = 0, av = 0;
            const unsigned char *n = lxb_dom_attr_qualified_name(attr, &an);
            const unsigned char *v = lxb_dom_attr_value(attr, &av);
            if(n && av && (std::strcmp((const char *) n, "href") == 0 || std::strcmp((const char *) n, "xlink:href") == 0))
                href = (const char *) v;
        }
        if(!href || href[0] != '#') return;
        std::string want = href + 1;
        for(const auto &kv : p->map)
        {
            lxb_dom_node_t *cand = kv.second;
            if(!cand || cand->type != LXB_DOM_NODE_TYPE_ELEMENT) continue;
            const unsigned char *id = lxb_dom_element_get_attribute(lxb_dom_interface_element(cand),
                                                                     (const unsigned char *) "id", 2, nullptr);
            if(id && want == (const char *) id)
            {
                svg_serialize_children(p, cand, out, color, depth + 1);
                break;
            }
        }
        return;
    }

    out += '<';
    out += tag;
    for(lxb_dom_attr_t *attr = lxb_dom_element_first_attribute(element); attr;
        attr                = lxb_dom_element_next_attribute(attr))
    {
        size_t            an = 0, av = 0;
        const unsigned char *n = lxb_dom_attr_qualified_name(attr, &an);
        const unsigned char *v = lxb_dom_attr_value(attr, &av);
        if(!n || an == 0) continue;
        std::string aname((const char *) n, an);
        if(svg_skip_attr(aname)) continue;

        out += ' ';
        out += aname;
        out += "=\"";
        if(av)
        {
            std::string value((const char *) v, av);
            size_t      at = 0;
            while((at = value.find("currentColor", at)) != std::string::npos)
            {
                value.replace(at, 12, color);
                at += color.size();
            }
            svg_append_escaped(out, value.data(), value.size());
        }
        out += '"';
    }

    if(tag == "path" || tag == "rect" || tag == "circle" || tag == "ellipse" || tag == "line" || tag == "polygon" ||
       tag == "polyline")
    {
        out += "/>";
        return;
    }
    out += '>';
    svg_serialize_children(p, node, out, color, depth);
    out += "</";
    out += tag;
    out += '>';
}

static litehtml::element *svg_menu_item(litehtml::element *el)
{
    for(int i = 0; el && i < 6; ++i, el = el->parent().get())
    {
        const char *cls = el->get_attr("class");
        if(cls && std::strstr(cls, "el-menu-item")) return el;
    }
    return nullptr;
}

static void compat_draw_svg_icons(page *p, render_ctx_t *ctx, const position &clip)
{
    if(!p || !p->doc) return;
    int drawn = 0, failed = 0;
    for(const auto &kv : p->map)
    {
        lxb_dom_node_t *node = kv.second;
        if(!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT) continue;
        size_t            name_len = 0;
        const unsigned char *name = lxb_dom_element_local_name(lxb_dom_interface_element(node), &name_len);
        if(!name || name_len != 3 || std::strncmp((const char *) name, "svg", 3) != 0) continue;

        litehtml::element *el = kv.first;
        if(!el) continue;
        if(el->css().get_display() == litehtml::display_none ||
           el->css().get_visibility() != litehtml::visibility_visible)
            continue;

        // Two categories that are not"page icons"SVG :
        // - Sprite container for iconify: directly on body, zero, invisible;
        // - Fallback SVG in `<img>` : The picture itself is drawn by the host and the svg inside cannot be pasted by the icon again.
        // 两类不是"页面图标"的 SVG：
        // - iconify 的 sprite 容器：直接挂在 body 上、0,0、不可见；
        // - `<img>` 里的 fallback SVG：图片本身由宿主绘制，里面的 svg 不能再按图标贴一次。
        litehtml::element *par0 = el->parent().get();
        const char       *ptag = par0 ? par0->get_tagName() : nullptr;
        const char       *pcls = par0 ? par0->get_attr("class") : nullptr;
        if((ptag && (_stricmp(ptag, "body") == 0 || _stricmp(ptag, "img") == 0)) ||
           (pcls && std::strstr(pcls, "img")))
            continue;
        std::shared_ptr<litehtml::render_item> ri = el->get_render_item();
        position                                pos;
        if(ri)
            pos = ri->get_placement();
        else if(el->parent() && el->parent()->get_render_item())
            pos = el->parent()->get_render_item()->get_placement();
        else
            continue;

        int w = ri ? (int) ri->width() : (int) pos.width;
        int h = ri ? (int) ri->height() : (int) pos.height;
        if(w <= 0 || h <= 0)
        {
            w = h = 16;
        }
        int x = (int) pos.x;
        int y = (int) pos.y - p->scroll_y;

        // Menu items are `el-icon + span` flex rows; upstream flex layout moves icons to the right of text Side
        // (actually measured x ≈ 100, and text from pos.x + 40). Compatible drawing already press"left icon + right text"
        // A calibration has been set, where the icon is placed in the icon slot to the left of the 12px.
        // 菜单项是 `el-icon + span` 的 flex 行；上游 flex 布局把图标排到了文字右边
        // （实测 x≈100，而文字从 pos.x+40 起）。兼容绘制已经按"左图标 + 右文字"
        // 定了口径，这里把图标统一放回左侧 12px 的图标槽，16px 居中。
        litehtml::element *menu = svg_menu_item(el);
        bool               menu_active = false;
        if(menu)
        {
            if(std::shared_ptr<litehtml::render_item> mri = menu->get_render_item())
            {
                position mp = mri->get_placement();
                w = h = 16;
                x     = (int) mp.x + 12;
                y     = (int) mp.y + ((int) mp.height - h) / 2 - p->scroll_y;
            }
            const char *mcls = menu->get_attr("class");
            menu_active      = mcls && std::strstr(mcls, "is-active") != nullptr;
        }
        if(x >= (int) clip.x + (int) clip.width || x + w <= (int) clip.x || y >= (int) clip.y + (int) clip.height ||
           y + h <= (int) clip.y)
            continue;

        // CurrentColor takes the element's own color; icons typically inherit the parent.
        // currentColor 取元素自己的 color；图标一般继承父级。
        litehtml::web_color col = el->css().get_color();
        if(menu_active) col = litehtml::web_color(64, 158, 255, 255);
        if(col.alpha == 0) col = litehtml::web_color(0, 0, 0, 255);
        char color[16];
        std::snprintf(color, sizeof(color), "#%02x%02x%02x", col.red, col.green, col.blue);

        const char *vb = el->get_attr("viewBox");
        if(!vb) vb = el->get_attr("viewbox");

        std::string svg;
        svg.reserve(1024);
        svg += "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"";
        svg += std::to_string(w);
        svg += "\" height=\"";
        svg += std::to_string(h);
        svg += "\"";
        if(vb && *vb)
        {
            svg += " viewBox=\"";
            svg_append_escaped(svg, vb, std::strlen(vb));
            svg += "\"";
        } else
        {
            svg += " viewBox=\"0 0 ";
            svg += std::to_string(w);
            svg += " ";
            svg += std::to_string(h);
            svg += "\"";
        }
        svg += ">";
        svg_serialize_children(p, node, svg, color, 0);
        svg += "</svg>";

        std::vector<unsigned char> rgba;
        if(!mini_ele::svg_rasterize(svg, w, h, rgba))
        {
            failed++;
            continue;
        }
        render_blit_rgba(ctx, rgba.data(), w, h, x, y, w, h, el->css().get_effective_opacity());
        drawn++;
    }
    if(drawn || failed)
        std::fprintf(stderr, "[svg] 图标 %d 个已绘制，%d 个光栅化失败\n", drawn, failed);
}

// Element Plus's `.el-menu-item` is the block in the structure: litehtml will build it. Out
// Render_item, but `document::draw` cannot walk this piece (menu block is not drawing, background colour test)
// It also proves that it is not covered by a parent. Bottom of line: only belts `el-menu-item`
// The category element supplements the background + text and geometry still takes the spacehtml calculation of its own placement, without moving the third-party source code.
// Element Plus 的 `.el-menu-item` 是 `<a><li>` 结构里的块：litehtml 会给它建出
// render_item，但 `document::draw` 走不到这一支（菜单项整块不进绘制，背景色测试
// 也证明不是被父级盖住）。这里按**明确支持的子集**兜底：只对带 `el-menu-item`
// 类的元素补一次背景 + 文本，几何仍取 litehtml 自己算出的 placement，不动第三方源码。
static void compat_draw_menu_items(page *p, render_ctx_t *ctx, const position &clip)
{
    if(!p || !p->doc) return;
    for(const auto &kv : p->map)
    {
        litehtml::element *el = kv.first;
        if(!el) continue;
        const char *cls = el->get_attr("class");
        if(!cls || !std::strstr(cls, "el-menu-item")) continue;
        std::shared_ptr<litehtml::render_item> ri = el->get_render_item();
        if(!ri) continue;

        position pos = ri->get_placement();
        if(pos.y >= clip.y + clip.height || pos.y + ri->height() <= clip.y || pos.x >= clip.x + clip.width ||
           pos.x + ri->width() <= clip.x)
            continue;

        const litehtml::css_properties &css = el->css();
        // The selected state must also be taken CSS to calculate the value: previously here the hard code #ecf5ff/ #409eff, dark theme Down
        // It's going to make the first one a light blue bottom, and it doesn't match the sidebar. CSS Variables can now be dynamically analyzed and no longer go around the background.
        // 选中态也必须走 CSS 计算值：以前这里硬编码 #ecf5ff/#409eff，深色主题下
        // 会把首项画成浅蓝底，和侧栏对不上。CSS 变量现在能动态解析，就不再兜底色。
        litehtml::web_color bg = css.get_bg().m_color;
        float               opacity = css.get_effective_opacity();
        if(bg.alpha != 0)
        {
            uint32_t alpha = (uint32_t) (bg.alpha * opacity);
            render_fill_rect(ctx, (int) pos.x, (int) pos.y, (int) ri->width(), (int) ri->height(),
                             (alpha << 24) | ((unsigned) bg.blue << 16) | ((unsigned) bg.green << 8) | bg.red);
        }

        std::string text;
        el->get_text(text);
        size_t b = text.find_first_not_of(" \t\r\n");
        size_t e = text.find_last_not_of(" \t\r\n");
        if(b != std::string::npos) text = text.substr(b, e - b + 1);

        const litehtml::font_metrics &fm = css.get_font_metrics();
        litehtml::web_color fg = css.get_color();
        uint32_t fg_alpha = (uint32_t) (fg.alpha * opacity);
        int baseline = (int) pos.y + ((int) ri->height() - (int) fm.height) / 2 + (int) fm.ascent;
        render_draw_text(ctx, (render_font_t *) css.get_font(), text.c_str(), (int) pos.x + 40, baseline,
                         (fg_alpha << 24) | ((unsigned) fg.blue << 16) | ((unsigned) fg.green << 8) | fg.red);
    }
}

// Root-level filler explicit subset: grayscale() / invert().
// The"grey mode/weak mode"for pure-admin only adds <html> to the file, litehtml without processing,
// This is a post-processing exercise on 0x AABBGGRR pixels after the page is finished; original banners do not participate.
// 根级 filter 的明确子集：grayscale() / invert()。
// pure-admin 的“灰色模式/色弱模式”只给 <html> 加 filter，litehtml 不处理，
// 这里在页面内容画完后按 0xAABBGGRR 像素做一次后处理；原生横幅不参与。
static float compat_filter_amount(const std::string &filter, const char *name)
{
    std::string lower = filter;
    for(char &c : lower) c = (char) std::tolower((unsigned char) c);
    std::string key = std::string(name) + "(";
    size_t at = lower.find(key);
    if(at == std::string::npos) return -1.0f;
    const char *p = filter.c_str() + at + key.size();
    while(*p == ' ') ++p;
    char *end = nullptr;
    float v = std::strtof(p, &end);
    if(end == p) return 1.0f;
    if(end && *end == '%') v /= 100.0f;
    if(v < 0) v = 0;
    if(v > 1) v = 1;
    return v;
}

static void compat_apply_filter_rect(uint32_t *pixels, int width, int height, int stride_px, int x0, int y0, int x1,
                                     int y1, float gray, float invert)
{
    if(x0 < 0) x0 = 0;
    if(y0 < 0) y0 = 0;
    if(x1 > width) x1 = width;
    if(y1 > height) y1 = height;
    for(int y = y0; y < y1; ++y)
    {
        uint32_t *row = pixels + (size_t) y * stride_px;
        for(int x = x0; x < x1; ++x)
        {
            uint32_t c = row[x];
            float r = (float) (c & 0xFF);
            float g = (float) ((c >> 8) & 0xFF);
            float b = (float) ((c >> 16) & 0xFF);
            if(gray > 0.0f)
            {
                float lum = 0.2126f * r + 0.7152f * g + 0.0722f * b;
                r += (lum - r) * gray;
                g += (lum - g) * gray;
                b += (lum - b) * gray;
            }
            if(invert > 0.0f)
            {
                r += (255.0f - 2.0f * r) * invert;
                g += (255.0f - 2.0f * g) * invert;
                b += (255.0f - 2.0f * b) * invert;
            }
            uint32_t nr = (uint32_t) (r < 0 ? 0 : r > 255 ? 255 : r + 0.5f);
            uint32_t ng = (uint32_t) (g < 0 ? 0 : g > 255 ? 255 : g + 0.5f);
            uint32_t nb = (uint32_t) (b < 0 ? 0 : b > 255 ? 255 : b + 0.5f);
            row[x] = (c & 0xFF000000u) | (nb << 16) | (ng << 8) | nr;
        }
    }
}

static void compat_collect_filters(const std::shared_ptr<litehtml::element> &el, int depth,
                                   std::vector<std::pair<int, std::shared_ptr<litehtml::element>>> &out)
{
    if(!el) return;
    const std::string &filter = el->css().get_filter();
    if(!filter.empty() && filter != "none") out.emplace_back(depth, el);
    for(const auto &child : el->children())
    {
        compat_collect_filters(child, depth + 1, out);
    }
}

static void compat_apply_element_filters(page *p, uint32_t *pixels, int width, int height, int stride_px)
{
    if(!p || !p->doc || !pixels) return;
    std::shared_ptr<litehtml::element> root = p->doc->root();
    if(!root) return;

    std::vector<std::pair<int, std::shared_ptr<litehtml::element>>> filters;
    compat_collect_filters(root, 0, filters);
    if(filters.empty()) return;

    // The deep child is treated first, the parent container is treated later - the nested filter is effective only if you press CSS.
    // 深的孩子先处理，父容器后处理——嵌套 filter 才能按 CSS 组合生效。
    std::stable_sort(filters.begin(), filters.end(),
                     [](const std::pair<int, std::shared_ptr<litehtml::element>> &a,
                        const std::pair<int, std::shared_ptr<litehtml::element>> &b) { return a.first > b.first; });

    for(const auto &item : filters)
    {
        const std::string &filter = item.second->css().get_filter();
        float gray   = compat_filter_amount(filter, "grayscale");
        float invert = compat_filter_amount(filter, "invert");
        if(gray <= 0.0f && invert <= 0.0f) continue;

        litehtml::position box = item.second->get_placement();
        if(box.width <= 0_px || box.height <= 0_px) continue;
        int x0 = (int) box.x;
        int y0 = (int) box.y - p->scroll_y;
        int x1 = (int) (box.x + box.width);
        int y1 = (int) (box.y + box.height) - p->scroll_y;
        compat_apply_filter_rect(pixels, width, height, stride_px, x0, y0, x1, y1, gray, invert);
    }
}

// Stage 61: position: sticky top subset.
// Itehtml can now identify sticky, but it only leaves elements in the document stream and does not know the page scroll.
// Press Y- scroll_y before drawing each time it reaches the viewer and writes the margin
// Render_item; litehtml in draw_positioned branch unites the whole tree with this deviation.
// Only top:0 (or top:Npx); left or right / bottom / embedded scrolling packagings are supported.
// 阶段61：position:sticky 的顶部子集。
// litehtml 现在能识别 sticky，但它只把元素留在文档流里，不知道页面滚动。
// 每次绘制前按“文档 y - scroll_y”算它是否已经顶到视口上沿，把差值写进
// render_item；litehtml 在 draw_positioned 分支给整棵子树统一加这个偏移。
// 只支持 top:0（或 top:Npx）；左右 / bottom / 嵌套滚动容器暂不处理。
static void sticky_apply_offset(const std::shared_ptr<litehtml::render_item> &ri, page_t *p)
{
    if(!ri || !p) return;
    if(ri->src_el()->css().get_position() == litehtml::element_position_sticky)
    {
        int top = 0;
        litehtml::css_length off = ri->src_el()->css().get_offsets().top;
        if(!off.is_predefined() && off.units() == litehtml::css_units_px && off.val() > 0.0f)
            top = (int) off.val();

        litehtml::position box = ri->get_placement();
        int screen_top = (int) box.y - p->scroll_y;
        ri->set_sticky_dy(screen_top < top ? (litehtml::pixel_t) (top - screen_top) : 0_px);
    }
    for(const auto &child : ri->children())
        sticky_apply_offset(child, p);
}

static void sticky_apply(page_t *p)
{
    if(!p || !p->doc) return;
    std::shared_ptr<litehtml::render_item> root = p->doc->root_render();
    if(root) sticky_apply_offset(root, p);
}

int page_render(page_t *p, uint32_t *pixels, int width, int height, int stride_px)
{
    if(!p || !p->doc || !pixels) return -1;

    render_ctx_t *ctx = render_create(pixels, width, height, stride_px);
    if(!ctx)
    {
        std::fprintf(stderr, "[page] 渲染上下文创建失败\n");
        return -1;
    }

    p->cont->ctx = ctx;
    render_clear(ctx, p->background);

    // Crip is** document coordinates**:litehtml uses it to remove unpaved elements. Visible window after scrolling in document
    // It's the [ scroll_y, scroll_y + height], passing (0,0) will remove the entire section below.
    // clip 是**文档坐标**：litehtml 用它剔除画不到的元素。滚动后可见窗口在文档里
    // 就是 [scroll_y, scroll_y+height)，传 (0,0) 会把下面整片内容剔掉。
    position clip((pixel_t) 0, (pixel_t) p->scroll_y, (pixel_t) width, (pixel_t) height);
    sticky_apply(p);
    p->doc->draw((uint_ptr) ctx, 0, 0, &clip);

    compat_draw_menu_items(p, ctx, clip);
    compat_draw_svg_icons(p, ctx, clip);

    draw_canvases(p, ctx);
    draw_edit_caret(p, ctx);
    compat_apply_element_filters(p, pixels, width, height, stride_px);
    // Stage 49: The subpage is painted on the parent page; the parent page will not function inside the frame.
    // 阶段49：子页画在父页内容之上；父页的 filter 不应作用到 iframe 内部。
    draw_frames(p, pixels, width, height, stride_px, 0, 0, width, height);
    draw_degraded_banner(p, ctx, width);

    p->cont->ctx = nullptr;
    render_destroy(ctx);

    // The whole screen's been painted. Clear the dirt.
    // 整屏都画过了，脏区清空
    p->canvas_pending = 0;
    p->dirty      = 0;
    p->dirty_full = 0;
    p->dirty_rect_count = 0;
    p->dirty_scroll     = 0;
    // Stage 15, 2nd: Blit reconciliation for the next frame
    // 阶段15 第二片：给下一帧的 blit 对账
    p->last_scroll_y    = p->scroll_y;
    p->last_w           = width;
    p->last_h           = height;
    p->dirty_why  = NULL;
    return 0;
}

void page_invalidate(page_t *p)
{
    dirty_all(p, "暴露/重排请求");
}

void page_invalidate_rect(page_t *p, int x, int y, int w, int h)
{
    dirty_union_view(p, x, y, x + w, y + h);
}

int page_render_dirty(page_t *p, uint32_t *pixels, int width, int height, int stride_px)
{
    if(!p || !p->doc || !pixels) return -1;
    // No dirty zone: the buffer zone is still active, direct to the caller present
    // 没有脏区：缓冲区内容仍然有效，调用方直接 present 就行
    if(!p->dirty) return 1;

    // --- Phase 15, Second: rolling pixels -- --
    // The entire page is the only dirty screen that"almost works with the old picture": the whole thing is just flattened out.
    // So first, you push the pixels in the buffer zone, and then you redraw the exposed one.
    // Only when each of them can be checked**, or the whole screen returned:
    // - Dirty areas come purely from rolling (dirty_scroll) without mixing DOM reconstruction/canvas pixels;
    // - Or the same buffer, the same lens (the last w/h was the same as this);
    // - Last time it was really painted (last_scroll_y ! = -1), it's not more than visible height.
    // --- 阶段15 第二片：滚动搬像素（blit-scroll）---
    // 整页滚动是唯一一种"旧画面几乎全有用"的脏屏：内容只是整体平移了 dy。
    // 所以先把缓冲区里的页面像素按 dy 搬一次，再把露出来的那条重画。
    // 只在**每一项都能核对**时才搬，否则退回整屏：
    // - 脏区纯粹来自滚动（dirty_scroll），没有混进 DOM 重建 / canvas 像素；
    // - 还是同一块缓冲、同一个视口（上次渲染的 w/h 与本次一致）；
    // - 上次真的画过（last_scroll_y != -1），位移没超过可见高。
    int blit_dy = 0;
    if(p->dirty_full && p->dirty_scroll && !p->degraded && p->dirty_rect_count == 0 &&
       !p->canvas_pending && p->last_scroll_y >= 0 && p->last_w == width && p->last_h == height &&
       p->top_inset >= 0 && p->top_inset < height)
    {
        int page_top = p->top_inset;
        int page_h   = height - page_top;
        int dy       = p->scroll_y - p->last_scroll_y;
        if(dy > 0 ? (dy < page_h) : (-dy < page_h)) blit_dy = dy;
    }

    if(blit_dy != 0)
    {
        int page_top = p->top_inset;
        int rows     = height - page_top - (blit_dy > 0 ? blit_dy : -blit_dy);
        size_t pitch = (size_t) stride_px * 4;
        if(blit_dy > 0)
        {
            // Moves content up: line y ← old line y+dy; shows bottom blit_dy line
            // 内容上移：第 y 行 ← 原来的第 y+dy 行；露出的是底部 blit_dy 行
            std::memmove(pixels + (size_t) page_top * stride_px,
                         pixels + (size_t) (page_top + blit_dy) * stride_px,
                         (size_t) rows * pitch);
            p->dirty_rects[0].x0 = 0;
            p->dirty_rects[0].y0 = height - blit_dy;
        } else
        {
            // Moves content down: line y ← old line y+dy (dy negative number, source above); top blit_dy line revealed
            // 内容下移：第 y 行 ← 原来的第 y+dy 行（dy 负数，源在上面）；露出的是顶部 blit_dy 行
            std::memmove(pixels + (size_t) (page_top - blit_dy) * stride_px,
                         pixels + (size_t) page_top * stride_px,
                         (size_t) rows * pitch);
            p->dirty_rects[0].x0 = 0;
            p->dirty_rects[0].y0 = page_top;
        }
        p->dirty_rects[0].x1 = width;
        p->dirty_rects[0].y1 = (blit_dy > 0) ? height : page_top - blit_dy;
        p->dirty_rect_count  = 1;
        p->dirty_full        = 0;
        p->dirty             = 1;
        ++p->blit_count;
        if(p->blit_count <= 3 || (p->blit_count % 64) == 0)
            std::fprintf(stderr, "[page] 搬 %d px + 补条 %d px（blit-scroll #%d）\n", blit_dy,
                         (blit_dy > 0 ? blit_dy : -blit_dy), p->blit_count);
    }

    render_ctx_t *ctx = render_create(pixels, width, height, stride_px);
    if(!ctx)
    {
        std::fprintf(stderr, "[page] 渲染上下文创建失败\n");
        return -1;
    }

    p->cont->ctx = ctx;

    if(p->dirty_full || p->degraded)
    {
        // The whole screen path: and page_render is exactly the same (the downgraded hint is to cross the whole screen and follow here)
        // 整屏路径：和 page_render 完全一致（降级提示条要横跨整屏，也走这里）
        render_clear(ctx, p->background);
        position clip((pixel_t) 0, (pixel_t) p->scroll_y, (pixel_t) width, (pixel_t) height);
        p->doc->draw((uint_ptr) ctx, 0, 0, &clip);
        compat_draw_menu_items(p, ctx, clip);
    compat_draw_svg_icons(p, ctx, clip);
        draw_canvases(p, ctx);
        draw_frames(p, pixels, width, height, stride_px, 0, 0, width, height);
        draw_edit_caret(p, ctx);
        std::fprintf(stderr, "[page] 重绘 %dx%d（整屏，原因：%s）\n", width, height,
                     p->dirty_why ? p->dirty_why : (p->degraded ? "降级" : "首帧"));
    } else if(p->dirty_rect_count <= 0)
    {
        // Extreme: dirty is up but one rectangle is missing (repeated out of sight).
        // At this point, the buffer zone is still in effect.
        // 极端情况：dirty 立起来了但矩形一个没记住（矩形全在视口外被丢弃）。
        // 此时缓冲区其实仍然有效，按"没有脏区"处理，别白画一遍。
        p->dirty = 0;
        p->dirty_full = 0;
        return 1;
    } else
    {
        // Stage 15, part two: rectangle by rectangle. Two layers crip without one:
        // 1 ctx ' s tailor (view mouth coordinates) guarantees that no elements will be painted outside the dirty area;
        // 2 To document: :crip (document coordinates) of draw lets litehtml jump through a box that is not in the dirty zone.
        // This way, the partial redrawing really saves the work, not"shows the whole screen again."
        // 阶段15 第二片：逐个矩形重画。两层 clip 缺一不可：
        // ① ctx 的裁剪栈（视口坐标）保证不会有元素画到脏区外面；
        // ② 传给 document::draw 的 clip（文档坐标）让 litehtml 自己跳过不在脏区里的盒子，
        // 这样局部重绘才真的省下工作量，而不是"画全屏再裁一遍"。
        long long area = 0;
        for(int i = 0; i < p->dirty_rect_count; i++)
        {
            int dx = p->dirty_rects[i].x0;
            int dy = p->dirty_rects[i].y0;
            int dw = p->dirty_rects[i].x1 - dx;
            int dh = p->dirty_rects[i].y1 - dy;
            if(dw <= 0 || dh <= 0) continue;
            area += (long long) dw * dh;

            render_push_clip(ctx, dx, dy, dw, dh);
            render_fill_rect(ctx, dx, dy, dw, dh, p->background);
            position clip((pixel_t) dx, (pixel_t) (dy + p->scroll_y), (pixel_t) dw, (pixel_t) dh);
            p->doc->draw((uint_ptr) ctx, 0, 0, &clip);
            draw_canvases(p, ctx);
            draw_frames(p, pixels, width, height, stride_px, dx, dy, dx + dw, dy + dh);
            draw_edit_caret(p, ctx);
            render_pop_clip(ctx);
        }

        // Logs are also closed: timer pages are re-painted four times a second, and strip-by-barrel is a brush.
        // 日志同样收敛：定时器页面每秒 4 次局部重绘，逐条打就是刷屏（阶段7 的 1839 行就是这么来的）
        ++p->repaint_count;
        if(p->repaint_count <= 3 || (p->repaint_count % 64) == 0)
        {
            if(p->dirty_rect_count == 1)
                std::fprintf(stderr, "[page] 重绘 #%d %d,%d %dx%d（脏区）\n", p->repaint_count,
                             p->dirty_rects[0].x0, p->dirty_rects[0].y0,
                             p->dirty_rects[0].x1 - p->dirty_rects[0].x0,
                             p->dirty_rects[0].y1 - p->dirty_rects[0].y0);
            else
                std::fprintf(stderr, "[page] 重绘 #%d %d 块 %lld px（多矩形脏区）\n", p->repaint_count,
                             p->dirty_rect_count, area);
        }
    }

    draw_degraded_banner(p, ctx, width);

    p->cont->ctx = nullptr;
    render_destroy(ctx);

    p->dirty      = 0;
    p->dirty_full = 0;
    p->dirty_rect_count = 0;
    p->dirty_scroll     = 0;
    // Stage 15, 2nd: Blit reconciliation for the next frame
    // 阶段15 第二片：给下一帧的 blit 对账
    p->last_scroll_y    = p->scroll_y;
    p->last_w           = width;
    p->last_h           = height;
    p->dirty_why  = NULL;
    p->canvas_pending = 0;
    return 0;
}

int page_drop_file(page_t *p, const char *path, int x, int y)
{
    if(!p || !p->js || !path || !path[0]) return 0;

    // Take a real hover hit with the same caliber and mouse click;
    // Press point again when the drop point is missing, avoiding over_node and stopping in the same frame.
    // 走一次真实的 hover 命中，坐标口径和鼠标点击完全一致；
    // 落点没有元素时再按点找一次，避免 over_node 还停在上一帧。
    page_mouse_move(p, x, y);
    lxb_dom_node_t *target = p->over_node;
    if(!target) target = hit_node(p, x, y, nullptr);
    if(!target) return 0;

    bool handled = mini_ele::js_drop_file(p->js, target, path);
    if(handled) rebuild_if_dirty(p);
    return handled ? 1 : 0;
}

void page_set_top_inset(page_t *p, int top_inset)
{
    if(!p) return;
    if(top_inset < 0) top_inset = 0;
    p->top_inset = top_inset;
}

int page_blit_count(page_t *p)
{
    return p ? p->blit_count : 0;
}

int page_dirty_rect_count(page_t *p)
{
    return p ? p->dirty_rect_count : 0;
}

int page_document_height(page_t *p)
{
    if(!p || !p->doc) return 0;
    return (int) p->doc->height();
}

// Stage 6: Document title (window title). No `<title>` returns the empty string and the caller determines the background case
// 阶段6：文档标题（窗口标题用）。没有 `<title>` 返回空串，由调用方决定兜底文案
const char *page_title(page_t *p)
{
    return p ? p->title : "";
}

// Stage 17 40: Check original dimensions for img.naturalWidth /naturalHeight/complete.
// 阶段17 第四十片：给 img.naturalWidth / naturalHeight / complete 查原始尺寸。
int page_active_image_size(const char *src, int *out_w, int *out_h)
{
    if(out_w) *out_w = 0;
    if(out_h) *out_h = 0;
    if(!g_active_page || !g_active_page->cont || !src || !src[0]) return 0;
    return g_active_page->cont->intrinsic_size(src, out_w, out_h);
}

int page_active_image_pixels(const char *src, int *out_w, int *out_h, const unsigned char **out_rgba)
{
    if(out_w) *out_w = 0;
    if(out_h) *out_h = 0;
    if(out_rgba) *out_rgba = nullptr;
    if(!g_active_page || !g_active_page->cont || !src || !src[0]) return 0;
    return g_active_page->cont->image_pixels(src, out_w, out_h, out_rgba);
}

// End of the extern C linkage block
// extern "C" 链接块结束
}

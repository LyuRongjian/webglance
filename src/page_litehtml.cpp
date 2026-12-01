// page_litehtml.cpp -- the only C++ translation unit (rule R2).
// Responsibility: implement litehtml::document_container and translate layout results into render_olive draw calls.
// Rule R3: color byte-order conversion happens only in cvt_color() in this file; everywhere else uses 0xAABBGGRR.
// page_litehtml.cpp —— 唯一的 C++ 编译单元（规矩 R2）
// 职责：实现 litehtml::document_container，把布局结果翻译成 render_olive 的绘制调用。
// 规矩 R3：颜色字节序转换只在本文件的 cvt_color() 里做，其它地方一律用 0xAABBGGRR。

#include "page.h"
#include "storage_win.h"
#include "net_win.h"
#include "js_dom.h"
// Stage 14: canvas bitmap registry (the page layer does not include canvas_ity.hpp).
// 闃舵14锛?canvas> 浣嶅浘娉ㄥ唽琛紙page 灞備笉 include canvas_ity.hpp锛?
#include "canvas_host.h"
// Stage 17, part 26: rasterize inline SVG icons.
// 阶段17 第二十六片：内联 SVG 图标光栅化
#include "svg_host.h"
#include "lexbor_bridge.h"
#include "render_olive.h"
// Stage 24: embedded Eruda 3.4.3 (the DevTools panel).
// 闃舵24锛氬唴宓岀殑 Eruda 3.4.3锛圖evTools 闈㈡澘锛?
#include "eruda_asset.h"
// Stage 25/45: @font-face (inline data URI and external URL fonts).
// 闃舵25/45锛欯font-face锛堝唴鑱?data URI 涓庡閮?URL 瀛椾綋锛?
#include "font_face.h"
// Stage 47: SRI verification for external resources.
// 闃舵47锛氬閾捐祫婧?SRI 鏍￠獙
#include "sri.h"
// Stage 49: charset decoding for iframe child documents.
// 闃舵49锛歩frame 瀛愭枃妗ｅ瓧绗﹂泦瑙ｇ爜
#include "text_encoding.h"

// Stage 17, part 26: an SVG icon must serialize its DOM subtree back into standalone SVG. Read the public Lexbor C API directly here (read-only; do not touch third-party sources).
// 阶段17 第二十六片：SVG 图标要把 DOM 子树序列化回独立 SVG。这里直接读 Lexbor 的
// 公开 C API（只读，不碰第三方源码）。
#include <lexbor/dom/dom.h>
#include <lexbor/html/html.h>

#include <litehtml.h>
#include <litehtml/render_item.h>
#include <SDL3/SDL.h>

#include <cmath>
#include <chrono>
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
#include <unordered_set>
#include <vector>


using namespace litehtml;

namespace {

// Supported subset: Element Plus / pure-admin colors and spacing rely heavily on CSS variables (`--el-color-primary`, `var(--el-menu-bg-color)`), and upstream litehtml does not understand `var()`. Without expansion the whole declaration is dropped as invalid (selected state, menu icon colors and theme colors all disappear). Expand variables from the default layer (first definition) before CSS enters litehtml; later overrides such as `.dark` do not participate, because this engine only promises the light desktop profile.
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

// Collect `--name: value` from CSS text. Only the first occurrence of a variable counts: the default layer comes first, `.dark` / component-local overrides come later, so dark-theme values never leak onto light pages.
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

// Expand `var(--x)` / `var(--x, fallback)`. Nested values need several rounds (at most 8).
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
        // Unbalanced parentheses: leave it to litehtml as an invalid value.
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

// web_color -> internal uniform format (the only conversion point for rule R3).
// web_color → 内部统一格式（规矩 R3 的唯一转换点）
inline uint32_t cvt_color(const web_color &c)
{
    return MKE_RGBA(c.red, c.green, c.blue, c.alpha);
}

// First text-shadow entry: x / y / blur / color. The return value says whether it is usable; use_current means the color was currentColor and the caller fills in the body color.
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

// background_layer's four radii -> render_corner[4] for the raster layer (order: top-left / top-right / bottom-right / bottom-left).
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

// Stage 49: the iframe layout stand-in. Upstream litehtml only recognizes the tag and has no iframe element; add a replaced element here:
// - default 300x150, with width/height attributes mapped to CSS sizes;
// - it draws no children itself; the page layer renders the real child document into this content box.
// Do not modify deps/litehtml: return our own class from document_container::create_element.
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
    // Stage 4: document-level scroll offset. litehtml's on_scroll only handles overflow scroll containers, so whole-page scrolling is ours -- shift document coordinates up while drawing and add them back during hit testing.
    // 阶段4：文档级滚动偏移。litehtml 的 on_scroll 只管 overflow 滚动容器，
    // 整页滚动得自己做——所以绘制时统一把文档坐标抬上去，命中测试时再加回来。
    int            scroll_y = 0;
    // Stage 34: `<a href>` clicks are forwarded to the JS layer (resolve relative addresses, detect same-document); empty = the page has no engine yet.
    // 阶段34：`<a href>` 点击转给 JS 层（解析相对地址、判同文档）；空 = 页面还没建引擎
    mini_ele::js_engine *js = nullptr;
    // litehtml tells us the current CSS cursor through set_cursor; the main loop switches the mouse shape accordingly.
    // litehtml 通过 set_cursor 告诉我们当前 CSS cursor，主循环据此换鼠标形状
    std::string    cursor;

    std::map<std::string, render_font_t *>  fonts;
    std::map<std::string, render_image_t *> images;
    // Multiple stylesheets on the same page share one variable table: the first definition in the default layer wins.
    // 同一页面的多份样式表共用一份变量表：默认档第一次定义为准。
    std::map<std::string, std::string> css_vars;
    // Stage 47: `<link integrity>` verification must find the corresponding link node back in the Lexbor tree; page_create attaches it after parsing, and the container does not own it.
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

    // Stage 25: the font cache key grows from `size:weight` to `family list:size:weight:registration generation`. When the generation (font_face_generation) changes, the page registered new @font-face faces and old keys expire naturally, with no need to clear them one by one.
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

        // Try the family list front to back: use an in-memory font when @font-face matches, otherwise fall back to a system font.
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
            if(!f) std::fprintf(stderr, "[page] 瀛楀彿 %d 鐨勫瓧浣撳垱寤哄け璐n", size_px);
        }
        fonts[key] = f;
        return f;
    }

    std::string resolve_url(const char *src, const char *baseurl) const
    {
        if(!src) return std::string();
        std::string s(src);
        // Stage 17, part 36: URL.createObjectURL for a local File. Do not implement a blob registry; map mini-file:///C:/... straight back to a local path.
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
            // Absolute network resources go straight downstream (images/HTTP byte fetch already support them).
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
        // Stage 37: a root path in an HTTP document must be joined back to the origin, not to the current directory. Example: page http://host/a/b.html + "/x.png" -> http://host/x.png.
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

    /* ---------------- 瀛椾綋 ---------------- */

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
        // Fonts are cached by the container and released together in its destructor (rule R11).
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

        // Rule R4: litehtml gives the line box top edge; baseline = top edge + ascent.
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
                    // 9-point approximation for soft shadows: heavy in the center, light on the outer rings, avoiding a hard-edged block.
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

    /*
 * ---------------- 背景 / 边框 ----------------
 */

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

        // Diagnostics: set WEBGLANCE_TRACE_FILL=1 to print the box and color of every solid fill.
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

        // Only the first outer shadow entry: x / y / blur / spread + color. Comma-separated multiple shadows and inset are skipped. Approximate blur with 8 concentric rounded rectangles: 8 layers stacked in the center, tapering outward.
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

        // Draw only the ring outside the box: a real box-shadow's full block would be covered by the element background, and without an offscreen layer the full block would leave gray patches on transparent elements such as tabs.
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

            // Top edge of the shadow ring.
            // 涓?
            render_fill_rect(c, sx, sy, sw, thick, col);
            // Bottom edge of the shadow ring.
            // 涓?
            render_fill_rect(c, sx, y + h + o1, sw, thick, col);
            // Left edge of the shadow ring.
            // 宸?
            render_fill_rect(c, sx, sy, thick, sh, col);
            // Right edge of the shadow ring.
            // 鍙?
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
        // Top edge of the border ring.
        // 涓?
        render_fill_rect(c, ox, oy, ow, t, col);
        // Bottom edge of the border ring.
        // 涓?
        render_fill_rect(c, ox, y + h + o, ow, t, col);
        // Left edge of the border ring.
        // 宸?
        render_fill_rect(c, ox, oy, t, oh, col);
        // Right edge of the border ring.
        // 鍙?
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

        // litehtml has already computed the four corner radii before calling this callback (see the bdr.radius assignment in html_tag.cpp).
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

    // Convert litehtml's color_points into the raster layer's stop array (color conversion happens only here, rule R3).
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

    /* ---------------- 鍥剧墖 ---------------- */

    // Stage 17, part 31: inline data:image/...;base64,... images. Decode only, no format inference; hand the bytes to render_image_load_memory.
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
            // Stage 17, part 32: remote images fetch bytes through WinHTTP, then decode in memory. A 5-second timeout per image; nullptr on failure, without affecting page layout.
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

    // Stage 17, part 40: original dimensions for JS naturalWidth/naturalHeight. Local files and data URIs decode on demand; http(s) only consults the already-loaded cache, so attribute reads never wait synchronously on the network.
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

    // Stage 64: lend pixels to WebGL's HTMLImageElement texture source. Shares one decode cache with intrinsic_size; the returned pointer is owned by the cache. http(s) uncached sources load synchronously; browser async/CORS semantics are not pursued.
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
            std::fprintf(stderr, "[page] 鍥剧墖鍔犺浇澶辫触锛?s\n", url.c_str());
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

        // litehtml passes src and baseurl separately; the images table is keyed by the full resolve_url path, so the same convention must be applied here or `<img>` never finds an already-loaded image.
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

    /* ---------------- 瑁佸壀 ---------------- */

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

    /*
 * ---------------- 环境 ----------------
 */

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
        // Stage 36: `target=_blank` opens a new tab in the same process; the tab's own document history is owned by the main loop's tab_slot. Other targets (_self/_top/named windows) still go to the current tab and do not pretend to have a WindowProxy.
        // 阶段36：`target=_blank` 开同一个进程里的新标签；标签自己的文档历史
        // 由主循环的 tab_slot 接管。其它 target（_self/_top/命名窗口）仍按
        // 当前标签处理，不假装有 WindowProxy。
        const char *target = el ? el->get_attr("target") : nullptr;
        if(target && target[0] && _stricmp(target, "_blank") == 0 &&
           mini_ele::js_engine_request_new_tab(js, url))
            return;
        // Stage 34: location semantics handed to JS. Same-document (#fragment) uses the real stack; cross-document records a request through js_host.request_navigation and the main loop rebuilds the page next frame.
        // 阶段34：交给 JS 的 location 语义。同文档（#片段）走真栈；跨文档由
        // js_host.request_navigation 记一笔，主循环下一帧重建页面。
        mini_ele::js_engine_request_navigation(js, url, 0);
    }

    void on_mouse_event(const element::ptr &, mouse_event event) override
    {
        // Stage 4: mouse enters/leaves an element. litehtml only gives enter/leave; JS-side mouseover/mouseout are dispatched centrally by page_mouse_move (which has coordinates and handles one target per move).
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
        // Stage 4: apply text-transform as well.
        // 阶段4 再做 text-transform
    }

    // Stage 47: digest for `<link rel=stylesheet integrity="...">`. litehtml's import_css only gives the URL, not element attributes; look it up in the parsed Lexbor tree. When several links share a URL, return the first one that carries integrity.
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
            // Stage 37: network branch for `<link rel=stylesheet>` and CSS @import. Accept only 2xx; on failure clear the text so a 404's HTML cannot pollute styles.
            // 阶段37：<link rel=stylesheet> 与 CSS @import 的网络分支。
            // 只接 2xx；样式表失败时清空 text，不让 404 的 HTML 污染样式。
            char *body    = nullptr;
            int   len     = 0;
            int   status  = 0;
            char *headers = nullptr;
            char  err[256] = {0};
            // Stage 47: a stylesheet is a subresource request; its SameSite context uses the document URL.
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
                        std::fprintf(stderr, "[sri] 澶栭摼鏍峰紡琛ㄨ鎷掔粷锛?s锛?s锛塡n", path.c_str(),
                                     sri_err[0] ? sri_err : "SRI 鏍￠獙澶辫触");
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
                std::fprintf(stderr, "[page] 缃戠粶 @import 澶辫触锛?s锛?s锛孒TTP %d锛塡n", path.c_str(),
                             err[0] ? err : "鏈煡鍘熷洜", status);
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
                    std::fprintf(stderr, "[sri] 澶栭摼鏍峰紡琛ㄨ鎷掔粷锛?s锛?s锛塡n", path.c_str(),
                                 sri_err[0] ? sri_err : "SRI 鏍￠獙澶辫触");
                    text.clear();
                    return;
                }
            }
            baseurl = path;
            text    = css;
            // Expand var() as soon as a stylesheet arrives: litehtml does not understand variables, and one step later the whole declaration is invalid.
            // 样式表一进来就展开 var()：litehtml 不认变量，晚一步就整条声明失效。
            resolve_css_vars(text, css_vars);
            font_face_scan_css_with_base(text.c_str(), text.size(), path.c_str());
        } else
        {
            std::fprintf(stderr, "[page] @import 澶辫触锛?s\n", path.c_str());
            text.clear();
        }
    }

    element::ptr create_element(const char *tag_name, const string_map &, const std::shared_ptr<document> &doc) override
    {
        // Stage 49: iframes go to the custom replaced element; all other tags still return nullptr so litehtml uses its own el_para / el_image / el_style specializations.
        // 阶段49：iframe 交给自定义替换元素；其余标签仍返回 nullptr，
        // 让 litehtml 走它自己的 el_para / el_image / el_style 等特化类。
        if(tag_name && std::strcmp(tag_name, "iframe") == 0)
            return std::make_shared<el_iframe>(doc);
        return nullptr;
    }
};

} /* namespace */

struct page;
// Stage 50: iframe sandbox bits. Default (sandbox attribute present but no allow-* flags) denies everything; when the sandbox attribute is absent these bits do not participate.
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

// Stage 49: host record for one iframe. litehtml only provides rectangles; this record holds the child page and message identity.
// 阶段49：一个 iframe 的宿主记录。litehtml 只给矩形，这里持有子 page 与消息身份。
struct embedded_frame
{
    lxb_dom_node_t *node = nullptr;
    // The child page is owned by the parent page.
    // 子 page 由父 page own
    page           *child = nullptr;
    std::string     id;
    // Parsed absolute URL; dynamic src is compared against it.
    // 宸茶В鏋愮殑缁濆 URL锛涘姩鎬?src 鐢ㄥ畠姣斿
    std::string     src;
    // Original srcdoc value; a dynamic change reloads as well.
    // srcdoc 鍘熷€硷紱鍔ㄦ€佹敼瀹冧篃瑕侀噸杞?
    std::string     srcdoc;
    std::string     origin;
    // Stage 50: allow-* bits; zero with present=1 means everything is denied.
    // 阶段50：allow-* 位；0 且 present=1 表示全禁
    unsigned        sandbox_flags = 0;
    int             sandbox_present = 0;
    // sandbox without allow-same-origin: origin is treated as "null".
    // sandbox 未 allow-same-origin：origin 按 "null"
    int             opaque_origin   = 0;
    int             failed = 0;
};

// Stage 49: cross-iframe message queue. An empty source_id means the message came from the parent window; non-empty means a child frame (the parent uses it to rebuild MessageEvent.source).
// 阶段49：跨 iframe 的消息队列。source_id 为空 = 来自父窗口；
// 非空 = 来自某个子 frame（父页收到时用它重建 MessageEvent.source）。
struct frame_message
{
    std::string json;
    std::string origin;
    std::string source_id;
};

// Stage 8: one element's layout snapshot entry (document coordinates + content fingerprint, see lexbor_node_signature).
// 阶段8：一个元素的布局快照条目（文档坐标 + 内容指纹，见 lexbor_node_signature）
struct page_snap
{
    lxb_dom_node_t *node = nullptr;
    int             x = 0, y = 0, w = 0, h = 0;
    // Actual paint bounds of the subtree (including overflowing glyphs), used to decide how much old content must be erased.
    // 子树实际绘制范围（含溢出的字形），用于"旧内容要擦掉多少"
    int             sx0 = 0, sy0 = 0, sx1 = 0, sy1 = 0;
    uint32_t        sig = 0;
};

// Stage 10: one container's scroll position (captured before a rebuild and restored by node afterwards, see scroll_state_save).
// 阶段10：一个容器的滚动位置（重建前拍、重建后按节点搬回去，见 scroll_state_save）
struct page_scroll_state
{
    lxb_dom_node_t *node = nullptr;
    int             top = 0;
    int             left = 0;
};

struct page {
    document::ptr   doc;    olive_container *cont = nullptr;
    int              width = 0;
    int              height = 0;
    // Stage 3: the mutable DOM is owned by Lexbor. After JS edits it, rebuild the doc from it (litehtml's rebuild_render_tree is private, so the whole tree is rebuilt). With no scripts this is the raw parse result.
    // 阶段3：可变 DOM 归 Lexbor 持有。JS 改完它，就按它重建 doc（litehtml 的 rebuild_render_tree 是私有的，只能整棵重建）。没有脚本时这里是 raw 解析结果。
    uint32_t         background = 0xFFFFFFFFu;
    lxb_html_document_t *lex = nullptr;
    // Stage 4: the JS runtime stays resident with the page (addEventListener callbacks must live until the page ends).
    // 阶段4：JS 运行时随页面常驻（addEventListener 的回调要活到页面结束）
    mini_ele::js_engine *js = nullptr;
    // Stage 7: scroll-position hooks handed to JS (the JS layer only knows these three function pointers, not litehtml).
    // 阶段7：交给 JS 的滚动位置钩子（JS 层只认这三个函数指针，不认识 litehtml）
    mini_ele::js_host    js_host{};
    // litehtml element -> Lexbor node; refilled on every document rebuild, and hit testing relies on it for the reverse lookup.
    // litehtml 元素 → Lexbor 节点；每次重建文档时重填，命中测试靠它反查
    mini_ele::element_node_map map;
    int             scroll_y  = 0;
    // Target at lbutton_down, used to decide whether this is a click.
    // lbutton_down 鏃剁殑鐩爣锛岀敤浜庡垽瀹?click
    lxb_dom_node_t *down_node = nullptr;
    // Current hover target, used for mouseover/mouseout.
    // 褰撳墠鎮仠鐩爣锛岀敤浜?mouseover/mouseout
    lxb_dom_node_t *over_node = nullptr;
    // Stage 12: keyboard event target (the focused element). The next part wires the focus chain and <input> editing into this field; when empty, keyboard events go to the document root -- document listeners always receive them and elements receive them by bubbling.
    // 阶段12：键盘事件的接收目标（焦点元素）。下一片接焦点链与 <input> 编辑时填这里；
    // 为空时键盘事件投给 document 根——document 监听器一定收到，元素靠冒泡收到。
    lxb_dom_node_t *focus_node = nullptr;
    // Contract (R18): a Lexbor parse failure falls back to gumbo, a path with no mutable DOM and no scripts or events. That degradation must not live only in the console -- draw a notice bar at the top of the window, otherwise it looks like a "renders but does not respond" bug.
    // 契约（R18）：Lexbor 解析失败会回退 gumbo，那条路径没有可变 DOM、脚本与事件都不可用。
    // 这种降级不能只留在控制台——画面顶部要画提示条，否则容易被误判成"能显示、点不动"的 bug。
    int             degraded  = 0;
    // Stage 4.5 dirty rectangles (**viewport coordinates**, not document coordinates): dirty = 0 means the buffer contents are still valid; dirty_full = 1 means repaint the whole screen. Mouse entry converts litehtml's redraw_box (document coordinates) into this space; scroll/resize/rebuild always repaint everything. Stage 15, part 2: changed from "union all changes into one rectangle" to **at most 8 rectangles** -- when the left and right halves of a container change, the old approach also repainted the large middle area.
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
    // Stage 15, part 2 blit-scroll ledger: the buffer size used for the last render plus that render's scroll_y. Moving pixels requires the same buffer and the same viewport; if either differs from this render, do not blit (a wrong blit is much harder to diagnose than no blit). top_inset comes from main (bar_height when a Clay top bar exists); those rows are never touched while blitting.
    // 阶段15 第二片 blit-scroll 的账本：
    // 上次渲染用的缓冲尺寸 + 那次的 scroll_y。搬像素的前提是"同一块缓冲、同一个视口"，
    // 任何一项与本次不符就不要搬（搬错比不搬难查得多）。
    // top_inset 由 main 告知（有 Clay 顶栏时 = bar_height），搬的时候不碰这些行。
    int             top_inset        = 0;
    // The last painted scroll offset is unknown until the first frame, so there is no ledger yet.
    // -1 = 还没画过，没账可对
    int             last_scroll_y    = -1;
    int             last_w = 0, last_h = 0;
    // How many times pixels were blitted (for self-checks and logs).
    // 鎼繃澶氬皯娆★紙鑷/鏃ュ織鐢級
    int             blit_count       = 0;
    // Set when this frame's dirty area comes purely from whole-page scrolling and can be blitted.
    // 1 = 鏈鑴忓尯绾补鐢?鏁撮〉婊氬姩"浜х敓锛屽彲鎼?
    int             dirty_scroll     = 0;
    // Reason for the full-screen repaint; used only for logging (R16).
    // 鏁村睆閲嶇粯鐨勫師鍥狅紝鍙敤浜庢棩蹇楋紙R16锛?
    const char     *dirty_why = NULL;
    /*
 * 阶段6：文档标题（窗口标题用）。阶段15 起不再只认载入那一刻：
 * `JS 改 document.title` → js_host.set_title → 这里更新；主循环每帧比对，变了就 SDL_SetWindowTitle。
 */
    char            title[256] = {0};
    /*
 * 阶段7：scroll 事件的派发深度。JS 在 scroll 回调里再改 scrollTop 时先挡一层，
 * 免得两个处理函数互相触发直到爆栈
 */
    int             scroll_depth = 0;
    /*
 * 阶段7：最后一次鼠标位置（视口坐标）。DOM 重建会把 litehtml 的悬停状态清空，
 * 而页面里只要有定时器/rAF 在改 DOM，重建就是常态——重建后必须用这个位置把
 * 悬停重新判定一次，否则指针不动时 :hover 会一直是死的（窗口态实测踩到）
 */
    int             last_mx = 0, last_my = 0;
    int             has_mouse = 0;
    /*
 * 阶段8：局部重绘用的布局快照。每次重建前拍一次旧的（Lexbor 节点 → 文档坐标盒子 +
 * 指纹），重建 render 完再拍一次新的，两边的差就是"真正变了的地方"。
 */
    std::vector<page_snap> snap;
    /*
 * 阶段8：重建次数的累计，只用于把日志收敛成"每 64 次一行"（原来每次一行会刷屏）
 */
    int             rebuild_count = 0;
    /*
 * 阶段8：局部重绘次数，同样只用于日志收敛
 */
    int             repaint_count = 0;
    /*
 * 阶段9：被 overflow 容器吃掉滚轮的次数，只用于日志收敛
 */
    int             scroll_count = 0;
    /*
 * 阶段10：JS 写 scrollTop 写不动的提示次数（只提示前几次，免得刷屏）
 */
    int             elem_scroll_warn = 0;
    /*
 * 阶段10：重建前的容器滚动位置（按 Lexbor 节点记，重建后原样搬回）
 */
    std::vector<page_scroll_state> scroll_state;
    /*
 * 阶段12 第三片：输入框编辑态。value 的唯一真源是 DOM 里的那个文本节点，
 * 这里只是"焦点进来时的副本 + 光标下标 + 有没有被改过"，用于算 change 事件和画光标。
 */
    lxb_dom_node_t *edit_node    = nullptr;
    std::string     edit_value;      /* 鐒︾偣杩涙潵閭ｄ竴鍒荤殑鍊硷紙鍒?change锛?*/
    int             edit_caret   = 0; /* *字节下标**（UTF-8）：插入/删除按码点走，但落点必须是字节 */
    int             edit_changed = 0;
    /*
 * 阶段16 第一片：IME 组合态。preedit 只用于**显示**（画在光标处、带下划线），不写进 DOM——
 * 写进去就得处理"提交时替换哪一段"，还会让 JS 在 input 里读到拼音。候选窗由 SDL/系统画。
 */
    std::string     edit_preedit;
    int             preedit_sel_start = -1; /* 组合串里的选区起点（字节），-1 = 没给 */
    int             preedit_sel_len   = -1;
    /*
 * 阶段16 第一片：刚由**按键**插进去的那个可打印 ASCII（0 = 没有）。
 * 同一次按键 SDL 会同时给 keydown 和 TEXT_INPUT，TEXT_INPUT 到达时靠它去重。
 */
    int             edit_key_char     = 0;
    /*
 * 阶段16 第二片：选区。锚点 = "不动的那一头"（字节下标），活动端就是 edit_caret。
 * -1 或与 edit_caret 相等都表示**没有选区**——这样"Shift 扩选后缩回原处"能自然退化成光标。
 */
    int             edit_sel_anchor   = -1;
    /*
 * 阶段13 第一片：localStorage 的落盘文件（%LOCALAPPDATA%\webglance\storage\<hash>.dat）。
 * 页面层只做"整份读写字节"，序列化格式归 JS 层（js_dom.cpp 的 storage_*）。
 */
    std::string     storage_path;
    std::string     page_url;
    std::string     document_url;
    std::string     request_base;
    std::string     initial_hash;
    /*
 * 阶段34：JS 发来的导航意图。只记字符串/标志，重建页面在主循环做。
 */
    std::string     pending_nav;
    std::string     pending_nav_url;
    int             pending_nav_replace = 0;
    int             pending_reload      = 0;
    std::string     pending_reload_url;   /* 閲嶈浇鐢ㄥ綋鍓?location.href锛屼繚浣??query#hash */
    /*
 * 阶段35：跨文档后退/前进意图（delta 相对当前文档）
 */
    int             pending_history     = 0;
    int             pending_history_delta = 0;
    int             doc_history_len     = 0;
    /*
 * 阶段36：`<a target="_blank">` 新标签意图（绝对 file:/// URL）
 */
    int             pending_new_tab     = 0;
    std::string     pending_new_tab_url;
    /*
 * 阶段14：canvas 有像素更新。和 dirty 分开记：dirty 是"DOM 变了要整棵重建"，
 * canvas_pending 只表示"有画布要重贴一次"，重建反而不该发生（见 canvas_changed 的注释）。
 * 贴图走的是和 tile 一样的路径：按画布盒子取脏区，下一帧只重画那几个盒子。
 */
    int             canvas_pending = 0;
    /*
 * 阶段24：Eruda DevTools。injected = eruda.js 已经进了页面全局并 init 过；
 * visible 是我们自己记的面板显示状态（真值在 eruda 那边，但每次切换都是我们发起的，
 * 记一份能省掉"回读 JS 再判断"的往返，也避免"JS 还没建好面板"时状态错位）。
 */
    int             devtools_injected = 0;
    int             devtools_visible  = 0;
    /*
 * 阶段49：iframe 树。父 page 持有子 page；子 page 只持 parent_page 裸指针
 * （销毁顺序固定为"先子后父"，见 page_destroy）。
 */
    page *parent_page = nullptr;
    int   frame_depth = 0;
    std::string frame_id;      /* 鏈〉鍦ㄧ埗椤甸噷鐨?frame id锛涢《灞備负绌?*/
    std::string origin;        /* 文档 origin（http(s) 用 scheme://host:port，file 用 file://） */
    std::vector<std::unique_ptr<embedded_frame>> frames;
    embedded_frame *hover_frame = nullptr; /* 褰撳墠鎸囬拡涓嬬殑 iframe */
    embedded_frame *active_frame = nullptr; /* 褰撳墠閿洏/杈撳叆/Caret 褰掑睘鐨?iframe */
    embedded_frame *down_frame = nullptr;   /* 鎸変笅鍙戠敓鍦ㄥ摢涓?iframe锛堟姮璧?鐐瑰嚮鎸夊畠闂幆锛?*/
    embedded_frame *scroll_frame = nullptr; /* 闃舵50锛氭鍦ㄦ嫋鍝釜瀛愬抚鐨勬粴鍔ㄦ潯 */
    int             scroll_grab  = 0;       /* 鎷栨粴鍔ㄦ潯鏃讹紝鎷囨寚鍐呯殑鎶撳彇鍋忕Щ */
    std::vector<frame_message> inbox;       /* 寰呮淳鍙戠殑 postMessage */
    /*
 * 阶段50：本页自身作为 iframe 时的 sandbox 状态。只影响本页能发起的动作
 * （popups / modals / top navigation），渲染与输入不受影响。
 */
    int             sandbox_present = 0;
    unsigned        sandbox_flags   = 0;
    int             opaque_origin   = 0;
};

/*
 * 阶段17 第四十片：当前活动页。js_dom 的 img naturalWidth 属性要用页面容器里的
 * 图片缓存，但 JS 层拿不到 page_t；单页面外壳下用一个指针足够。
 */
static struct page *g_active_page = nullptr;

/*
 * 阶段49：page_create 的内部版本。parent/frame_id 让子 page 在跑脚本前就拿到
 * "我在哪个 iframe 里"，window.parent / postMessage 才有落脚点。
 */
extern "C" {
static page *page_create_internal(const char *html, int width, int height, const page_options *opts,
                                  page *parent, const char *frame_id, int frame_depth);
static void page_destroy_internal(page *p);
}

/*
 * ------------------------------ 阶段49：iframe 基础工具 ------------------------------
 */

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

/*
 * 阶段50：sandbox 是"空格分隔的 allow-* 列表"。写了属性但没有 allow-scripts
 * 就意味着脚本全禁；这与浏览器"空 sandbox 最严格"的语义一致。
 */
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

/*
 * http(s) → scheme://host[:port]；file → file://；其它给空串。
 * 同源判断只用它，不尝试把 file 页面做成真正 opaque origin。
 */
static std::string url_origin(const std::string &url)
{
    if(url.compare(0, 7, "http://") == 0 || url.compare(0, 8, "https://") == 0)
    {
        size_t scheme = url.find("://");
        size_t slash  = url.find('/', scheme + 3);
        return slash == std::string::npos ? url : url.substr(0, slash);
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

/*
 * 从响应头/文档前 4KB 找 charset（与 main.c/host_api.cpp 同口径的轻量版）。
 */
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
        std::fprintf(stderr, "[iframe] 瀛愭枃妗ｅ瓧绗﹂泦瑙ｇ爜澶辫触锛?s锛夛細%s\n", charset.c_str(),
                     err[0] ? err : "鏈煡閿欒");
        return std::string(body, (size_t) len);
    }
    std::string result(utf8, (size_t) out_len);
    std::free(utf8);
    return result;
}

static std::string resolve_frame_url(page *p, const std::string &src)
{
    if(src.empty() || src == "about:blank") return "about:blank";
    if(src.compare(0, 8, "file:///") == 0 || src.compare(0, 7, "http://") == 0 ||
       src.compare(0, 8, "https://") == 0 || src.compare(0, 5, "data:") == 0)
        return src;
    if(!p || !p->cont) return src;
    std::string base = !p->document_url.empty() ? p->document_url : p->page_url;
    return p->cont->resolve_url(src.c_str(), base.c_str());
}

static bool load_frame_document(page *parent, const std::string &src, const std::string &srcdoc,
                                std::string &body_out, std::string &final_url_out)
{
    if(!srcdoc.empty())
    {
        body_out      = srcdoc;
        final_url_out = parent && !parent->document_url.empty() ? parent->document_url : "about:srcdoc";
        return true;
    }
    if(src.empty() || src == "about:blank")
    {
        body_out      = "<!DOCTYPE html><html><head><meta charset=\"utf-8\"></head><body></body></html>";
        final_url_out = "about:blank";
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
        /*
 * iframe 是子帧导航：SameSite Lax 不因它放行跨站 cookie。
 */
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

    if(rc != 0 || status < 200 || status >= 300)
    {
        std::fprintf(stderr, "[iframe] 瀛愭枃妗ｅ姞杞藉け璐ワ細%s锛圚TTP %d锛?s锛塡n", src.c_str(), status,
                     err[0] ? err : "empty response");
        if(body) mini_ele_bytes_free(body);
        if(headers) mini_ele_bytes_free(headers);
        if(final_url) mini_ele_bytes_free(final_url);
        body_out      = "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>iframe error</title>"
                        "</head><body style=\"font:13px sans-serif;color:#888;padding:8px\">iframe 鍔犺浇澶辫触</body></html>";
        final_url_out = src;
        return false;
    }
    /* 200 的空正文是合法的空白文档（common/blank.html 就是空文件）。 */
    if(!body || len <= 0)
    {
        std::string final_copy = (final_url && final_url[0]) ? std::string(final_url) : src;
        if(body) mini_ele_bytes_free(body);
        if(headers) mini_ele_bytes_free(headers);
        if(final_url) mini_ele_bytes_free(final_url);
        body_out      = "<!DOCTYPE html><html><head><meta charset=\"utf-8\"></head><body></body></html>";
        final_url_out = final_copy;
        return true;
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
                std::fprintf(stderr, "[iframe] 閿€姣?%s锛坉epth=%d锛塡n", f->id.c_str(),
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

/*
 * 阶段50：把"一个 iframe 节点 → 子 page"的创建/重载抽出来。动态新增、动态改
 * src/srcdoc、sandbox 变化都走这里；已有 frame 记录时保留 id 与代理身份，
 * 只换掉子 page（等价于浏览器里的子帧导航）。
 */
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

    std::string body, final_url;
    bool        loaded = load_frame_document(p, resolved, srcdoc, body, final_url);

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
    else if(!srcdoc.empty() && p->cont)
    {
        base_dir     = p->cont->base_dir;
        document_url = !p->document_url.empty() ? p->document_url : p->page_url;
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
    /*
 * sandbox 没有 allow-scripts：连 JS 引擎都不建，脚本与事件回调都不存在。
 */
    opts.disable_scripts   = (s_present && !(sflags & kSandboxScripts)) ? 1 : 0;
    opts.sandbox_present   = s_present ? 1 : 0;
    opts.sandbox_flags     = sflags;

    page *child = page_create_internal(body.c_str(), iw, ih, &opts, p, id.c_str(), p->frame_depth + 1);
    if(!child)
    {
        std::fprintf(stderr, "[iframe] 瀛?page 鍒涘缓澶辫触锛?s\n", resolved.c_str());
        return false;
    }
    child->parent_page    = p;
    child->frame_id       = id;
    child->sandbox_present = s_present ? 1 : 0;
    child->sandbox_flags   = sflags;
    /*
 * 没有 allow-same-origin 的 sandbox 子帧按 opaque origin 处理：父页不能读 DOM，
 * postMessage 的 origin 是 "null"。有 allow-same-origin 才沿用真实 origin。
 */
    child->opaque_origin = (s_present && !(sflags & kSandboxSameOrigin)) ? 1 : 0;
    if(child->opaque_origin) child->origin = "null";

    if(existing)
    {
        destroy_frame_child(p, existing);
        existing->child          = child;
        existing->src            = resolved;
        existing->srcdoc         = srcdoc;
        existing->origin         = child->origin;
        existing->sandbox_present = s_present ? 1 : 0;
        existing->sandbox_flags   = sflags;
        existing->opaque_origin   = child->opaque_origin;
        existing->failed          = loaded ? 0 : 1;
        std::fprintf(stderr, "[iframe] 瀛愬抚閲嶈浇 %s锛?s锛?dx%d锛宒epth=%d锛塡n", id.c_str(),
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
        f->origin          = child->origin;
        f->sandbox_present = s_present ? 1 : 0;
        f->sandbox_flags   = sflags;
        f->opaque_origin   = child->opaque_origin;
        f->failed          = loaded ? 0 : 1;
        p->frames.push_back(std::move(f));
        std::fprintf(stderr, "[iframe] 瀛愬抚 %s锛?s锛?dx%d锛宒epth=%d锛塡n", id.c_str(),
                     resolved.c_str(), iw, ih, child->frame_depth);
    }
    /* iframe 的 load 事件：WPT 里大量 async_test 靠 iframe.onload 收尾。子帧是同步建出来的，
     * 但 contentWindow 的 JS 代理要等下一次 tick 才稳定；这里排队，js_tick 下一帧派发。 */
    if(p->js)
        mini_ele::js_queue_frame_load(p->js, node);
    return true;
}

static bool frame_descriptor_changed(page *p, lxb_dom_node_t *node, embedded_frame *f)
{
    if(!p || !node || !f) return false;
    std::string src    = frame_attr(node, "src");
    std::string srcdoc = frame_attr(node, "srcdoc");
    std::string sattr  = frame_attr(node, "sandbox");
    bool        s_present = lxb_dom_element_has_attribute(lxb_dom_interface_element(node),
                                                         reinterpret_cast<const lxb_char_t *>("sandbox"), 7);
    unsigned    sflags = s_present ? parse_sandbox_flags(sattr) : 0;
    std::string resolved = resolve_frame_url(p, src);
    return f->src != resolved || f->srcdoc != srcdoc || f->sandbox_present != (s_present ? 1 : 0) ||
           f->sandbox_flags != sflags;
}

/*
 * 阶段49/50：扫描父页 DOM 里的 iframe，按 DOM 现状同步子帧树：
 *   - DOM 里还有、记录没有 → 新建；
 *   - 记录还在、DOM 里没了 → 销毁并移除；
 *   - src / srcdoc / sandbox 变了 → 重载子 page，保留 id。
 * 这样 createElement/appendChild/removeChild/setAttribute 都能生效，不再只在首次载入时扫一次。
 */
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
        for(lxb_dom_node_t *c = node->first_child; c; c = c->next)
        {
            if(node_is_iframe(node)) continue;
            stack.push_back(c);
        }
    }

    /*
 * 先删掉已经脱离 DOM 的 frame（以及它整棵子 page）。
 */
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
            if(frame_descriptor_changed(p, node, f)) create_or_reload_frame(p, node, f);
            continue;
        }
        if((int) p->frames.size() >= kMaxFrames)
        {
            std::fprintf(stderr, "[iframe] 鍗曢〉瓒呰繃 %d 涓?iframe锛屽拷鐣ュ墿浣橽n", kMaxFrames);
            break;
        }
        create_or_reload_frame(p, node, nullptr);
    }
}

/*
 * 兼容旧调用点：首次建页时就是"同步一遍"。
 */
static void load_iframes(page *p)
{
    sync_iframes(p);
}


/*
 * 从 HTML 源码里取 `<title>…</title>` 的文本（去首尾空白、压掉换行、解几个常见实体）。
 * 为什么不从 DOM 取：lexbor 与 gumbo 两条路径的树不一样，而标题只在 <head> 出现一次，
 * 扫源码对两条路径都一样准，也不用把 DOM 指针借出来（R1 不碰第三方源码）。
 * 已知限制：JS 后来改 document.title 不会反映到窗口标题。
 */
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
        if(*s == '<') break; /* </title> */
        unsigned char c = (unsigned char) *s;
        if(c == '\r' || c == '\n' || c == '\t') c = ' ';
        if(c == ' ' && (n == 0 || out[n - 1] == ' ')) continue; /* 压掉连续空白与首空格 */
        if(c == '&')
        {
            /*
 * 只认五个最常见的实体，认不出就原样保留一个 '&'
 */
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

/* ------------------------------ 闃舵7锛欽S 璇诲啓鐨勬粴鍔ㄤ綅缃?------------------------------ */

/*
 * JS 层的 scrollTop 只能通过这三个回调进出页面层（js_dom 不认识 litehtml，R2）。
 * 写入一律走 page_scroll 的"增量"接口，夹取、标脏、发 scroll 事件都在那一处完成。
 */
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
    page_scroll(p, y - p->scroll_y); /* 无变化时它自己返回 0，不会白标脏 */
}

/* ------------------------------ 闃舵4.5锛氳剰鐭╁舰 ------------------------------ */

/*
 * 整屏脏：滚动、resize、窗口重新暴露都走这里；DOM 重建只在"变化面过大"时退回到这里
 */
static void dirty_all(page *p, const char *why)
{
    if(!p) return;
    p->dirty           = 1;
    p->dirty_full      = 1;
    p->dirty_rect_count = 0; /* 整屏了，矩形列表没有意义 */
    p->dirty_scroll    = 0;
    if(why) p->dirty_why = why;
}

/*
 * 整页滚动专用：整屏脏，但标记成"可搬"。
 * 单独开一个入口而不是比字符串，是因为"滚动"这个原因文案改一次就会让 blit 悄悄失效，
 * 而这种失效在画面上一时看不出来（只是慢一点）。
 */
static void dirty_all_scroll(page *p)
{
    dirty_all(p, "婊氬姩");
    p->dirty_scroll = 1;
}

/*
 * 阶段15 第二片：多矩形脏区。两个矩形"碰到"（含 2 px 以内的缝）就合并——
 * 缝 2 px 是为了不让"输入框里每敲一个字都前后各脏一条"这种高频小变化撑爆 8 个槽。
 * 合并本身宁可多画一点，也不能漏画：漏一个像素就是和整屏重绘对不上。
 */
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

/*
 * 把列表里互相碰到的矩形反复并掉，直到没有一对相交
 */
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
            j = i + 1; /* 并完之后面积变大，前面的也要重新判一次 */
        }
    }
}

/*
 * 视口坐标的矩形并进脏区；完全在视口外就丢弃
 */
static void dirty_union_view(page *p, int x0, int y0, int x1, int y1)
{
    if(!p || !p->doc) return;

    if(x0 < 0) x0 = 0;
    if(y0 < 0) y0 = 0;
    if(x1 > p->width) x1 = p->width;
    if(y1 > p->height) y1 = p->height;
    if(x1 <= x0 || y1 <= y0) return;

    if(p->dirty_full) return; /* 已经是整屏，不用再记矩形 */

    page::dirty_rect r = { x0, y0, x1, y1 };

    /*
 * 先看能不能直接并进某个已有矩形（最常见的情况：同一个按钮的 hover 前后两次）
 */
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

    /*
 * 8 个槽都满了：并进"长完最小"的那个。这比"直接退整屏"温和得多：
 * 满槽本身通常意味着屏幕已经花得差不多，但并一次往往仍然只覆盖一块区域。
 */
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

/*
 * litehtml 给的是**文档坐标**的盒子，减 scroll_y 换成视口坐标
 */
static void dirty_doc_box(page *p, const position &box)
{
    if(!p) return;
    int x0 = (int) box.x;
    int y0 = (int) box.y - p->scroll_y;
    dirty_union_view(p, x0, y0, x0 + (int) box.width, y0 + (int) box.height);
}

/*
 * ------------------------------ 阶段49：iframe 几何 / 合成 / 命中 ------------------------------
 */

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

/*
 * 指针是否落在某个 iframe 的内容盒里；命中时顺带给子页本地坐标。
 */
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

/*
 * 阶段50：子帧自己的竖向滚动条。宽度 12px，盖在内容右侧（overlay 风格，和现代
 * 移动 WebView 一致），不改变子页 viewport 宽度；拖动时按拇指比例算目标 scroll_y。
 */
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
    *thumb_y = top; /* 杞ㄩ亾鍐呯浉瀵逛綅缃?*/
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

/*
 * 命中子帧滚动条时返回 frame，并给出指针在轨道内的局部 y。
 */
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

/*
 * 拖动时按"拇指位置 → 比例"算目标 scroll_y；点轨道空白则先把拇指中心跳到指针处。
 */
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


/*
 * 把子页画到父缓冲。完全可见且脏区覆盖整块时直接画进父缓冲（零拷贝）；
 * 否则先画到临时缓冲再按交集拷贝，保证部分滚出视口/局部脏区不越界。
 */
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
        int inset = p->top_inset;
        if(inset < 0) inset = 0;
        if(inset > height / 2) inset = 0;
        int sy = b.y - p->scroll_y + inset;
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

/*
 * ------------------------------ 阶段8：重建后的局部重绘 ------------------------------
 */

static void grow_with_descendants(const litehtml::element *el, int &x0, int &y0, int &x1, int &y1);

/* 鎷嶅揩鐓э細鎶?Lexbor 鑺傜偣 鈫?褰撳墠鐩掑瓙 + 鍐呭鎸囩汗"璁颁笅鏉ャ€? * 蹇呴』鍦?render() 涔嬪悗鎷嶏紙render 涔嬪墠鎵€鏈夌洅瀛愮殑鍧愭爣閮芥槸 0锛夈€?*/
/* litehtml 排版的收尾阶段可能丢掉元素（head、重复根、被 display:none 整棵摘掉的子树），
 * 而 p->map 里是裸指针，后面每次按 map 取 get_placement 都会踩已释放内存。
 * 每轮 render 之后按当前文档树剪一遍，只保留可达元素。 */
static void gather_live_elements(const litehtml::element *el,
                                 std::unordered_set<const litehtml::element *> &live)
{
    if(!el) return;
    live.insert(el);
    for(const auto &child : el->children())
        gather_live_elements(child.get(), live);
}

static void prune_dead_map(page *p)
{
    if(!p || !p->doc) return;
    std::unordered_set<const litehtml::element *> live;
    std::shared_ptr<litehtml::element> root = p->doc->root();
    gather_live_elements(root.get(), live);
    size_t before = p->map.size();
    p->map.erase(std::remove_if(p->map.begin(), p->map.end(),
                                [&](const std::pair<litehtml::element *, lxb_dom_node_t *> &kv) {
                                    return live.find(kv.first) == live.end();
                                }),
                 p->map.end());
    if(p->map.size() != before)
        std::fprintf(stderr, "[page] 剪掉失效元素映射 %zu 个（重建后元素已被 litehtml 释放）\n",
                     before - p->map.size());
}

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

/*
 * 阶段8：一个元素"实际画到哪儿"= 自己的盒子 ∪ 所有后代的盒子。
 * 只看自己的盒子不够：定宽盒子里有没换行的长文本时，字形会溢出自己的盒子
 * （events.html 的按钮就是这样，实测漏掉 996 个像素）。文本片段是它的子元素，
 * 子元素的盒子才是字形的真实范围。
 */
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

/*
 * 拿新布局跟快照比，把"变了的地方"并成一块脏区。返回 1 表示有东西要重画。
 * 判"变了"的两条：盒子坐标/尺寸变了（重排），或指纹变了（文字/样式/属性变了）。
 * 为什么不只看盒子：定宽盒子里把 "3" 改成 "4"，盒子一模一样，只有字形变了——
 * 那种情况只有指纹能看出来，而它恰好是定时器计数器最常见的样子。
 */
static int dirty_from_diff(page *p)
{
    if(!p || !p->doc) return 0;

    size_t n_old = p->snap.size();

    /*
 * 节点指针 → 快照下标；Lexbor 节点的指针在两次重建之间不变，可以直接当 key
 */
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
            ++added; /* 新出现的元素（脚本插进来的） */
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
            /*
 * 旧位置（含旧子树溢出的部分）要是不重画，旧内容会留在原地
 */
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
            ++removed; /* 被脚本删掉的元素 */
            grow(p->snap[i].sx0, p->snap[i].sy0, p->snap[i].sx1 - p->snap[i].sx0,
                 p->snap[i].sy1 - p->snap[i].sy0);
        }
    }

    if(!any) return 0; /* 閲嶅缓浜嗭紝浣嗙敾闈笂涓€鐐规病鍙樷€斺€旇繛閲嶇粯閮界渷浜?*/

    /*
 * 边缘留 2 px：文字的降部/抗锯齿会超出盒子一两像素（实测 events.html 的按钮下沿
 * 正好在脏区外多出 1 行 2 个像素），不留这点余量就会留下一条旧边。
 */
    ux0 -= 2;
    uy0 -= 2;
    ux1 += 2;
    uy1 += 2;

    int w = ux1 - ux0, h = uy1 - uy0;
    /*
 * 变化面太大就退回整屏：几十个小盒子拼出来的并集反而不比一次整屏便宜，
 * 而且这种"页面整体重排"的场景本来就没有局部可画
 */
    long area = (long) w * (long) h;
    bool full = area > (long) p->width * (long) p->height * 6L / 10L;
    if(full)
    {
        dirty_all(p, "DOM rebuild (too much changed)");
    } else
    {
        dirty_union_view(p, ux0, uy0 - p->scroll_y, ux1, uy1 - p->scroll_y);
    }

    /*
 * 日志收敛：前 3 次逐条打，之后每 64 次一条（旧的"每次一行"在定时器页面上会刷到几千行）。
 * 行里带上"变了几个盒子 / 脏区多大"，这也是局部重绘到底省了多少的唯一证据。
 */
    ++p->rebuild_count;
    if(p->rebuild_count <= 3 || (p->rebuild_count % 64) == 0)
    {
        std::fprintf(stderr, "[page] DOM 閲嶅缓 #%d锛氬彉鍖?%d / 鏂板 %d / 鍒犻櫎 %d 涓洅瀛愶紝鑴忓尯 %d,%d %dx%d%s\n",
                     p->rebuild_count, changed, added, removed, ux0, uy0 - p->scroll_y, w, h,
                     full ? "锛堥€€鍥炴暣灞忥級" : "");
    }
    return 1;
}

extern "C" {

/*
 * 阶段10 的元素级滚动钩子定义在 rebuild_if_dirty 之后（那里才能直接调重建），
 * 但 page_create 更早就把它们挂进 js_host，所以先在同一个链接段里给声明。
 */
static int  host_elem_scroll(void *user, lxb_dom_node_t *node, int horizontal);
static void host_set_elem_scroll(void *user, lxb_dom_node_t *node, int horizontal, int value);
/*
 * 阶段11 的元素几何钩子同理（page_create 里要挂进 js_host）
 */
static int  host_elem_metric(void *user, lxb_dom_node_t *node, int which);
static lxb_dom_node_t *host_offset_parent(void *user, lxb_dom_node_t *node);
/*
 * 阶段17 第七片：按视口坐标命中（document.elementFromPoint）
 */
static lxb_dom_node_t *host_hit_test(void *user, int x, int y);
static int            host_caret_at_x(void *user, lxb_dom_node_t *node, int x, int *byte_offset);
/*
 * 阶段17 第十片：getComputedStyle 的宿主实现（只暴露 litehtml css_properties 真有的字段）
 */
static int            host_computed_style(void *user, lxb_dom_node_t *node, const char *prop, char *buf, int cap);
/*
 * 阶段12 第二片的焦点钩子（同样要挂进 js_host）
 */
static lxb_dom_node_t *host_get_focus(void *user);
static size_t           host_get_value(void *user, lxb_dom_node_t *node, char *out, int cap);
static void             host_set_value(void *user, lxb_dom_node_t *node, const char *text);
static int              host_get_caret(void *user, lxb_dom_node_t *node);
static void             host_set_caret(void *user, lxb_dom_node_t *node, int caret);
/*
 * 阶段16 第二片的选区钩子（同样要挂进 js_host）
 */
static int              host_get_sel(void *user, lxb_dom_node_t *node, int *start, int *end);
static void             host_set_sel(void *user, lxb_dom_node_t *node, int start, int end);
static int             host_set_focus(void *user, lxb_dom_node_t *node);
/*
 * 阶段16 第二片：点击命中的两个小工具。page_mouse_down 在文件里出现得比它们早，
 * 所以先声明（定义在输入框编辑那一节，和 edit_caret_rect 同段）。
 */
static lxb_dom_node_t *input_ancestor(lxb_dom_node_t *n);
static int             edit_byte_at_x(page *p, lxb_dom_node_t *node, int doc_x);
static void            dirty_edit_box(page *p);
static int             page_focus_set(page *p, lxb_dom_node_t *node);
/*
 * 阶段14 的 canvas 脏区钩子（page_create 里要挂进 js_host）
 */
static void            host_invalidate_node(void *user, lxb_dom_node_t *node);
/*
 * 阶段15：document.title → 窗口标题（同样要在 page_create 里挂进 js_host）
 */
static void            host_set_title(void *user, const char *text);
/*
 * 阶段34：跨文档导航 / 重载的意图记录（也要在 page_create 里挂进 js_host）
 */
static int             host_request_navigation(void *user, const char *url, int replace);
static int             host_request_reload(void *user);
static int             host_request_history_go(void *user, int delta);
static int             host_history_length(void *user);
/*
 * 阶段36：`<a target="_blank">` 的新标签意图
 */
static int             host_request_new_tab(void *user, const char *url);

/*
 * 调试开关：WEBGLANCE_FORCE_FALLBACK=1 时强制走"Lexbor 解析失败 → 回退 gumbo"这条路径。
 * 存在的理由只有一个——降级提示条（R18）在真实环境里几乎触发不到，得有办法验证它。
 * 生产使用不要设这个环境变量。
 */
static bool force_fallback()
{
    const char *v = std::getenv("WEBGLANCE_FORCE_FALLBACK");
    return v && v[0] && v[0] != '0';
}

/*
 * 阶段13 第一片：localStorage 的字节出入口。页面层只知道""路径 + 缓冲""，
 * 文件位置与读写细节在 storage_win.cpp（windows.h 与 litehtml 有同名符号，不能同 TU），
 * 序列化格式在 js_dom.cpp。三层各管一段，谁换实现都不牵动另外两层。
 */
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

/*
 * 阶段13 第三片：`storage` 事件的三件原料。
 *  identity 直接给库文件路径（同一个 .dat = 同一个库）；stamp 是文件的"代"；
 *  url 是文档 URL（本工程按"页面所在目录"拼成 file:/// 形式）。
 */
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

/*
 * 阶段29：location.href 用**文档** URL。没有 document_url 时退回目录 URL，
 * 保持阶段26 之前的行为不变（纯内联页面本来就没有文件路径）。
 */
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

/*
 * 阶段49：iframe JS 桥的宿主侧。帧树只在页面层，JS 层按 id 找直接子帧；
 * 嵌套帧由各自的父页转发，跨层不遍历，避免一个 id 在整棵树里被误解。
 */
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
    /* about:blank / no-src frames inherit the parent document's origin. */
    if(!f->opaque_origin && (f->src.empty() || f->src == "about:blank")) return 1;
    /*
 * sandbox 未 allow-same-origin：不管 URL 是否相同都按 opaque origin 隔离。
 */
    if(f->opaque_origin || f->child->opaque_origin) return 0;
    if(getenv("WEBGLANCE_DIAG"))
        std::fprintf(stderr, "[diag] frame same-origin %s parent=[%s] child=[%s]\n", frame_id,
                     p->origin.c_str(), f->child->origin.c_str());
    return f->child->origin == p->origin ? 1 : 0;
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

static std::string js_quote(const std::string& s)
{
    std::string out = "\"";
    for(char c : s)
    {
        if(c == '\\' || c == '"') { out += '\\'; out += c; }
        else if(c == '\n') out += "\\n";
        else if(c == '\r') out += "\\r";
        else out += c;
    }
    out += '"';
    return out;
}

static int host_parent_set(void *user, const char *name, const char *json)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->parent_page || !p->parent_page->js || !name || !json) return 0;
    std::string code = "globalThis[" + js_quote(name) + "] = " + json + ";";
    char out[64] = {0}, err[256] = {0};
    return mini_ele::js_eval_global_capture(p->parent_page->js, code.c_str(), code.size(),
                                            "parent-set", out, (int) sizeof(out), err,
                                            (int) sizeof(err)) ? 1 : 0;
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

/*
 * 阶段50：sandbox 没写 allow-popups（或没写 allow-modals）时，对应动作直接拒绝。
 * 非 sandbox 页面一律允许。
 */
static int host_allow_popups(void *user)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->sandbox_present) return 1;
    return (p->sandbox_flags & kSandboxPopups) ? 1 : 0;
}

/*
 * 阶段13 第二片：fetch 的取字节出入口。页面层只判断"这是不是 http(s)"，
 * 真正的请求与文件读取都在 net_win.cpp（windows.h / winhttp.h 不能进这个 TU，见 R39）。
 * **同步**：调用它的脚本会阻塞到响应回来或超时——不开线程是 R12 的取舍。
 */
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

    /*
 * 阶段17 第二十九片：--base-url 时把**站点根路径**（"/login" 这种）解析成绝对
 * http(s)。页面自己的相对资源（"platform-config.json"）仍按 file:/// 页面目录取，
 * 否则登录页启动时读配置会被误发到 API 服务。
 */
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
        /*
 * 阶段37：HTTP 文档里的 fetch("data.json") 要落在文档同目录，
 * 不是本地文件系统。根路径 "/x" 拼回 origin。
 */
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
        std::fprintf(stderr, "[page] html 涓虹┖\n");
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

    /*
 * 阶段6：先把标题取出来（窗口标题要它，与解析器无关）
 */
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
    /*
 * 脚本执行前就要能查图片尺寸（img.naturalWidth），所以活动页在选项落地后就登记。
 */
    g_active_page = p;

    /*
 * 阶段13 第一片：localStorage 的落盘路径。按 base_dir 散列 => 同一目录的页面共用一个库；
 * 没有 base_dir 也能用（散列空串），只是所有"没给目录"的页面共用一条库。
 */
    {
        char path_buf[512] = {0};
        if(mini_ele_storage_path(opts ? opts->base_dir : nullptr, path_buf, (int) sizeof path_buf))
            p->storage_path = path_buf;
        else
            std::fprintf(stderr, "[storage] 绠椾笉鍑哄簱璺緞锛屾湰椤?localStorage 涓嶅彲鐢╘n");
    }

    /*
 * 阶段13 第三片：storage 事件的 url 字段 = 文档 URL。本工程页面没有真 URL，
 * 用"页面所在目录"拼一个 file:/// 形式；同目录的页面 url 相同，和浏览器的口径一致。
 * 阶段26 第一片：目录先补成**绝对路径**再拼。跑在 build\ 下用 --html ..\tests\x.html
 * 时 base_dir 是相对路径，location.href 会变成 "file:///../tests/"——锚点解析出来的
 * 地址也带 ".."，network 面板里就是一条看不懂的 URL。补成绝对路径后
 * location.href = "file:///C:/Users/…/tests/"，与浏览器口径一致。
 */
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
        /*
 * 阶段37：HTTP 文档的 page_url 本身就是网络目录，不能再套一层 file:///。
 * 本地文档仍按老口径：file:///C:/dir/。
 */
        p->page_url = http_base ? (d + "/") : ("file:///" + d + "/");
        /*
 * 阶段29：文档 URL（base_dir 的**文件名**部分由 main 传进来）。
 * 只接受绝对 file:/// 或 http(s)，别的写法宁可不用，免得 location.href 变成怪串。
 */
        if(opts->document_url && opts->document_url[0])
        {
            std::string u = opts->document_url;
            if(u.compare(0, 8, "file:///") == 0 || u.compare(0, 7, "http://") == 0 ||
               u.compare(0, 8, "https://") == 0)
                p->document_url = u;
        }
    }
    /*
 * 阶段17 第二十九片：请求基准（--base-url）。去掉尾斜杠，解析时统一补。
 */
    if(opts && opts->request_base && opts->request_base[0])
    {
        p->request_base = opts->request_base;
        while(!p->request_base.empty() && p->request_base.back() == '/') p->request_base.pop_back();
        std::fprintf(stderr, "[net] 璇锋眰鍩哄噯 = %s\n", p->request_base.c_str());
    }

    /*
 * 阶段49：origin 在跑脚本前就定下来。iframe.contentDocument 的同源判断、
 * postMessage 的 targetOrigin 都靠它；不在每次取用时重新猜。
 */
    {
        std::string doc_url = !p->document_url.empty() ? p->document_url : p->page_url;
        p->origin = url_origin(doc_url);
        if(p->origin.empty() && parent)
            p->origin = parent->origin; /* srcdoc / about:blank 缁ф壙鐖?origin */
        /*
 * 阶段50：opaque sandbox 在脚本执行前就把 origin 定成 "null"，
 * 否则首屏 <script> 里的 postMessage/window.open 会按真实 origin 放行。
 */
        if(p->sandbox_present && !(p->sandbox_flags & kSandboxSameOrigin))
        {
            p->opaque_origin = 1;
            p->origin        = "null";
        }
    }

    /*
 * 兼容档：Element Plus / pure-admin 这类后台模板的布局容器依赖浏览器 flex 的
 * "内容撑高"行为，上游 litehtml 在百分比高度 + 列向 flex 上会把盒折叠成 0，
 * 导致内容区被压成一条窄带、菜单项不进绘制。这里只对**明确支持的子集**
 * （Element Plus 后台页）做块级兜底，不改第三方源码，也不影响普通站点。
 */
    std::string compat_html_storage;
    const char *compat_html = html;
    if(html && std::strstr(html, "</head>"))
    {
        static const char kCompatCss[] =
            "<style id=\"miniele-compat\">"
            ".el-scrollbar__wrap,.el-scrollbar__view{display:block!important;height:100%!important}"
            ".outer-most{display:block!important}"
            /*
 * 阶段17 第三十五片：Element Plus 的 el-card 是 display:flex + column，
 * 上游 litehtml 对这个组合算不出自动高度，卡片和 body 都是 0 高，整页内容
 * 只剩 header 一行。明确支持子集里把卡片降级成块级（不影响卡片内其他组件）。
 */
            ".el-card{display:block!important}"
            ".el-card__body{display:block!important;height:auto!important}"
            /*
 * Element Plus 的输入框/下拉框边框是 inset box-shadow，litehtml 不画 inset
 * 阴影，控件会变成"没框的白块"。子集里换成等价 1px 实线边框。
 */
            ".el-input__wrapper,.el-select__wrapper,.el-textarea__inner{"
            "box-shadow:none!important;border:1px solid #dcdfe6!important}"
            /*
 * Element Plus 的弹窗遮罩是 fixed + left/right:0，上游 litehtml 对 fixed 的
 * right/bottom 不撑宽，且把 containing block 原点算到静态父级（实测 244,551），
 * 弹窗被推到视口外。明确支持子集里改成 absolute 锚到页面原点 + 视口宽高。
 */
            ".el-overlay,.el-overlay-dialog{position:absolute!important;left:0!important;top:0!important;"
            "width:100%!important;height:100%!important}"
            "</style>";
        compat_html_storage = std::string(html);
        size_t at = compat_html_storage.find("</head>");
        compat_html_storage.insert(at, kCompatCss);
        compat_html = compat_html_storage.c_str();
    }

    try
    {
        if(opts && opts->parser == 1)
        {
            /*
 * 阶段2/3：DOM 由 Lexbor 提供，litehtml 只做布局与绘制
 */
            p->lex = force_fallback() ? nullptr : mini_ele::lexbor_parse(compat_html);
            if(p->lex)
            {
                p->cont->lex_doc = p->lex; /* 闃舵47锛?link integrity> 鍙嶆煡 */
                /*
 * 阶段12 第三片：`<input value="abc">` 的初值要变成它的文本子节点才能被排版。
 * 这一步在建树之前做，第一次画出来就有值，不需要等焦点。
 */
                mini_ele::lexbor_init_input_values(mini_ele::lexbor_document_node(p->lex));
                p->doc = mini_ele::lexbor_build_document(p->lex, p->cont, litehtml::master_css, {}, &p->map,
                                                          p->cont->base_dir);
                if(p->doc)
                {
                    std::fprintf(stderr, "[page] 瑙ｆ瀽鍣?= Lexbor锛堥樁娈?/4锛夛紝litehtml 鍙仛甯冨眬涓庣粯鍒禱n");
                }
            } else
            {
                /* 鍥為€€鏄埢鎰忕殑锛氭ˉ鎺ュ眰鍑洪棶棰樻椂蹇呴』杩樿兘鐢诲嚭涓滆タ锛屽惁鍒欐棤娉曞垽鏂棶棰樺嚭鍦ㄦˉ鎺ヨ繕鏄覆鏌撱€?                 * 浣嗛檷绾ц鍙锛圧18锛夛細鑴氭湰涓庝簨浠跺湪杩欐潯璺緞涓婁笉鍙敤锛岀敾闈㈤《閮ㄧ敾鎻愮ず鏉°€?*/
                std::fprintf(stderr, "[page] Lexbor 瑙ｆ瀽澶辫触锛屽洖閫€鍒板唴缃?gumbo 瑙ｆ瀽鍣紙鑴氭湰涓庝簨浠朵笉鍙敤锛塡n");
                p->doc      = document::createFromString(estring(compat_html), p->cont);
                p->degraded = 1;
            }
        } else
        {
            p->doc = document::createFromString(estring(compat_html), p->cont);
            std::fprintf(stderr, "[page] 瑙ｆ瀽鍣?= gumbo锛坙itehtml 鍐呯疆锛夛紱gumbo 璺緞娌℃湁鍙彉 DOM锛屼笉鎵ц鑴氭湰\n");
        }
    } catch(const std::exception &e)
    {
        std::fprintf(stderr, "[page] HTML 瑙ｆ瀽寮傚父锛?s\n", e.what());
        delete p->cont;
        delete p;
        return nullptr;
    }

    if(!p->doc)
    {
        std::fprintf(stderr, "[page] HTML 瑙ｆ瀽澶辫触\n");
        mini_ele::lexbor_free_document(p->lex);
        delete p->cont;
        delete p;
        return nullptr;
    }

    /*
 * 阶段49：先建子帧，再跑父页脚本。父页脚本里的 iframe.contentWindow 才拿得到东西；
 * 子页脚本由子 page_create_internal 自己按文档顺序跑。
 */
    if(p->lex)
    {
        g_active_page = p;
        load_iframes(p);
        g_active_page = p;
    }

    /*
 * 阶段3/4：建 JS 引擎（运行时随页面常驻），跑内联 <script>。
 * DOM 改过就按改后的 DOM 整棵重建——litehtml 的重建渲染树入口是私有的。
 */
    if(p->lex && !(opts && opts->disable_scripts))
    {
        /*
 * 阶段7/10：把滚动位置以回调的形式交给 JS（整页滚动 + 元素级容器滚动都走这里）
 */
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
        p->js_host.get_sel         = host_get_sel; /* 阶段16 第二片：选区 */
        p->js_host.set_sel         = host_set_sel;
        p->js_host.storage_read    = host_storage_read;
        p->js_host.storage_write   = host_storage_write;
        p->js_host.storage_ident   = host_storage_ident;   /* 阶段13 第三片：storage 事件 */
        p->js_host.storage_stamp   = host_storage_stamp;
        p->js_host.page_url        = host_page_url;
    p->js_host.document_url    = host_document_url;   /* 闃舵29锛歭ocation.href 鐢ㄦ枃妗?URL */
    p->js_host.net_fetch       = host_net_fetch;   /* 阶段13 第二片：fetch */
    p->js_host.net_free        = host_net_free;
        p->js_host.invalidate_node = host_invalidate_node; /* 闃舵14锛歝anvas 灞€閮ㄨ剰鍖?*/
        p->js_host.set_title       = host_set_title;       /* 闃舵15锛歞ocument.title 鈫?绐楀彛鏍囬 */
        p->js_host.request_navigation = host_request_navigation; /* 阶段34：跨文档导航 → 主循环 */
        p->js_host.request_reload     = host_request_reload;
        p->js_host.request_history_go = host_request_history_go; /* 阶段35：跨文档 back/forward */
        p->js_host.history_length     = host_history_length;
        p->js_host.request_new_tab    = host_request_new_tab;    /* 闃舵36锛歵arget=_blank 鏂版爣绛?*/
        /*
 * 阶段49：iframe 桥
 */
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
        if(p->cont) p->cont->js = p->js; /* 阶段34：<a> 点击转给 JS 层 */
        if(p->js && !p->initial_hash.empty())
            mini_ele::js_engine_set_initial_hash(p->js, p->initial_hash.c_str());

        /*
 * 阶段11：内联脚本也要读得到布局（浏览器里布局对 JS 是同步可见的，读 clientHeight 立即有值）。
 * 本外壳原本是"脚本先跑、最后才 render"，于是脚本里读到的几何全是 0——几何 API 一上线就会
 * 被这个顺序绊住。所以脚本这棵树先 render 一次；代价是打开文件多一次布局（一次性，非每帧）。
 */
        if(p->doc) p->doc->render((pixel_t) width, render_all);
        prune_dead_map(p);

        bool dirty = p->js ? mini_ele::js_run_document_scripts(p->js) : false;
        if(dirty)
        {
            document::ptr rebuilt =
                mini_ele::lexbor_build_document(p->lex, p->cont, litehtml::master_css, {}, &p->map,
                                                p->cont->base_dir);
            if(rebuilt)
            {
                p->doc = rebuilt;
                std::fprintf(stderr, "[page] JS 鏀硅繃 DOM锛屽凡鎸夋柊 DOM 閲嶅缓娓叉煋鏍慭n");
            } else
            {
                std::fprintf(stderr, "[page] JS 鏀硅繃 DOM 浣嗛噸寤哄け璐ワ紝淇濈暀鑴氭湰鎵ц鍓嶇殑娓叉煋鏍慭n");
            }
        }
        /* 鍒濆鑴氭湰鐨勮剰鏍囪鍦ㄨ繖閲屾秷璐规帀锛屽埆璁╃涓€娆￠紶鏍囩Щ鍔ㄧ櫧閲嶅缓涓€娆?*/
        /* 脚本里就 append 的 iframe（async_test().step 的常见写法）也要同步子帧；
         * 初始 load_iframes 发生在脚本之前，这里补一次。 */
        sync_iframes(p);
        mini_ele::js_take_dirty(p->js);
    }

    /*
 * litehtml 必须 render() 之后才能 draw()，否则所有盒子的坐标都是 0
 */
    p->doc->render((pixel_t) width, render_all);
    snap_take(p); /* 阶段8：第一次重建要跟这份布局比 */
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
    /*
 * 阶段49：先销毁子帧。子 page 的 parent_page 是裸指针，父 page 还活着时它才有效。
 */
    destroy_frames(p);
    if(diag) { std::fprintf(stderr, "[destroy] frames done %p\n", (void *) p); std::fflush(stderr); }
    /* 椤哄簭瑕佺揣锛氬厛鏀?JS锛堢洃鍚櫒閲岀殑鍑芥暟瀵硅薄鎸囧悜 context锛夛紝鍐嶆斁鏂囨。涓?DOM */
    mini_ele::js_engine_destroy(p->js); /* 里面已经顺手 canvas_forget_document（阶段14） */
    if(diag) { std::fprintf(stderr, "[destroy] js done %p\n", (void *) p); std::fflush(stderr); }
    /* JS 寤轰笉璧锋潵锛堥檷绾ц矾寰勶級鏃剁敾甯冧篃鍙兘瀛樺湪杩囷紝杩欓噷鍐嶄繚闄╀竴娆♀€斺€旀寜鏂囨。娓呮槸骞傜瓑鐨?*/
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
    /* 椤甸潰瑙嗗彛 = 绐楀彛瀹㈡埛鍖?*鍑忓幓椤舵爮**锛氭祻瑙堝櫒閲?tab 鏍忎笉灞炰簬椤甸潰瑙嗗彛锛?     * 椤甸潰 100% 楂樺害涔熸墸鎺夊畠銆傞《鏍忛偅鍑犺浠嶇敱澶栧３鐢诲湪鏈€涓婇潰銆?*/
    int inset = p->top_inset;
    if(inset < 0) inset = 0;
    if(inset > height / 2) inset = 0; /* 鑿滃崟闈㈡澘灞曞紑鏃?main 鎶?inset 璁炬垚鏁村睆锛屽彧鐢ㄤ簬绂佹鎼繍 */
    int vh = height - inset;
    if(vh < 1) vh = 1;
    p->width  = width;
    p->height = height;
    p->cont->viewport_w = width;
    p->cont->viewport_h = vh;
    if(p->js) mini_ele::js_set_viewport(p->js, width, vh);
    /* 瑙嗗彛鍙樼煯鏃舵粴鍔ㄤ綅缃彲鑳借秺鐣岋紝鍏堝す浣忓啀甯冨眬 */
    int max_scroll = (int) p->doc->height() - vh;
    if(max_scroll < 0) max_scroll = 0;
    if(p->scroll_y > max_scroll) p->scroll_y = max_scroll;
    p->cont->scroll_y = p->scroll_y;
    p->doc->render((pixel_t) width, render_all);
    /* 閲嶆帓涔嬪悗鎵€鏈夊潗鏍囬兘鍙樹簡锛屾暣灞忚剰锛涘揩鐓т篃瑕侀噸鎷嶏紝鍚﹀垯涓嬩竴娆￠噸寤烘嬁鏃у嚑浣曞仛鍩虹嚎 */
    dirty_all(p, "瑙嗗彛鍙樺寲");
    snap_take(p);
    std::fprintf(stderr, "[page] 瑙嗗彛鍙樺寲 %dx%d锛屾寜鏂板搴﹂噸鎺掑悗鏂囨。楂樺害 = %d px\n", width, height,
                 (int) p->doc->height());
}

/* ------------------------------ 闃舵4锛氳緭鍏?------------------------------ */

/*
 * 把 litehtml 命中的元素翻成 Lexbor 节点；拿不到就返回 nullptr（点在空白处）
 */
static lxb_dom_node_t *hit_node(page *p, int x, int y, const litehtml::element *el)
{
    if(!p || !p->doc) return nullptr;

    /*
 * 阶段17 第二片：**按坐标自己命中一次**，不再只依赖 `get_over_element()`。
 * 后者只有"真 hover"（MOTION）才会刷新；自动化里 `Warp` 出来的点击、脚本刚建出来的节点，
 * 它可能还停在 `body` 上——症状是"点在按钮上，mousedown 却报 target=BODY"。
 * 用的正是 litehtml 自己在 on_mouse_over 里那套：从渲染树根按点找最深元素。
 * 坐标口径与 on_lbutton_down 一致（第一个 y 是文档坐标，第二个是视口坐标）。
 */
    std::shared_ptr<litehtml::element> by_point;
    if(std::shared_ptr<litehtml::render_item> root = p->doc->root_render())
    {
        by_point = root->get_element_by_point((pixel_t) x, (pixel_t) (y + p->scroll_y), (pixel_t) x,
                                              (pixel_t) y, nullptr);
    }

    const litehtml::element *pick = by_point ? by_point.get() : el;
    if(!pick) return nullptr;
    if(getenv("WEBGLANCE_DIAG"))
        fprintf(stderr, "[diag] HIT %s .%s id=%s @%d,%d box=%d,%d %dx%d\n", pick->get_tagName(),
                pick->get_attr("class"), pick->get_attr("id", ""), x, y,
                (int) pick->get_placement().x, (int) pick->get_placement().y,
                (int) pick->get_placement().width, (int) pick->get_placement().height);
    return mini_ele::lexbor_node_for_element(p->map, pick);
}

/*
 * 阶段17 第七片：`document.elementFromPoint(x, y)` 的宿主实现。
 * 口径与 hit_node 完全一致（x 视口横坐标、y 视口纵坐标，内部自己加页面滚动），
 * 区别只有一点：**没有 el 可以退**——点在空白处就交回 nullptr（浏览器给 null）。
 */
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

/*
 * 阶段17 第八片：`caretPositionFromPoint` 的横坐标 → 字节下标。
 * 复用点击落点那套（`edit_byte_at_x`，按每个前缀宽度取最近边界）；不是编辑框给 -1。
 */
static int host_caret_at_x(void *user, lxb_dom_node_t *node, int x, int *byte_offset)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->doc || !node || !byte_offset) return -1;
    int b = edit_byte_at_x(p, node, x);
    if(b < 0) return -1;
    *byte_offset = b;
    return 0;
}

/*
 * 阶段17 第十片：`getComputedStyle` 的宿主实现。
 * 只翻译 litehtml `css_properties` 真有的字段（display / position / 颜色 / 字号 / 行高 / 盒模型 /
 * 偏移 / 溢出 / 可见性 / z-index / 文本对齐）。没存的字段（font-family、font-weight、opacity、
 * transform）一律返回 -1，JS 层给空串——**不编值**，否则组件库拿着假值做分支比拿不到更糟。
 * 长度口径：能拿到 render_item 的用**布局后的像素**（width/height），其余用 css_length 的字符串
 * （可能是 `0` / `10px` / `50%`，与浏览器 computed value 在百分比上的差异写进 ROADMAP 边界）。
 */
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

/*
 * 长度 → computed 文本。litehtml 的 `to_string()` 给的是 "200.000000(px)" 这种调试格式，
 * 浏览器口径是 `200px`，所以自己按 `val()/units()` 拼（% 给 `50%`，预定义值给 `auto`）。
 */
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
    /*
 * opacity 现在参与绘制；transform 仍只支持 translate 子集，computed 先保持 none。
 */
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

/*
 * 阶段10：整棵重建会换掉全部元素，容器滚动位置必须按**节点**搬过去。
 * 为什么需要这一步：litehtml 的 restore_scroll_views 只活在它自己的 rebuild_render_tree 里，
 * 我们走的是"Lexbor DOM → 新建一棵 document"，那条路不搬滚动位置。症状很具体：
 * 页面在 scroll 监听器里改一个字（→ 触发重建），容器立刻跳回顶部，滚动条等于"一碰就回弹"。
 * 节点指针在两次重建之间不变（DOM 常驻），所以节点就是钥匙。
 */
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
        if(top == 0 && left == 0) continue; /* 回到 0 的容器不用搬，新树本来就在 0 */
        page_scroll_state s;
        s.node = kv.second;
        s.top  = top;
        s.left = left;
        p->scroll_state.push_back(s);
    }
}

/*
 * 重建 + render 之后把位置搬回新树。必须等 render 跑完——scroll_view 是在布局里才建出来的。
 * 这里从 0 开始滚到目标值（新树的 scroll_view 初值一定是 0），夹取仍然由 litehtml 负责。
 */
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

/*
 * 事件回调可能改了 DOM（textContent / style / 属性）。litehtml 的树看不到这些改动，
 * 只能整棵重建——和阶段3 脚本执行后的处理一致。返回 1 表示重建过。
 */
static int rebuild_if_dirty(page *p)
{
    if(!p || !p->js) return 0;
    if(!mini_ele::js_take_dirty(p->js)) return 0;

    /* 闃舵8锛?*涓嶈鍦ㄨ繖閲岄噸鎷嶅揩鐓?*銆侸S 宸茬粡鏀瑰畬 DOM 鎵嶈蛋鍒拌繖閲岋紝姝ゅ埢鎷嶄笅鏉ョ殑
     * 鎸囩汗鍜岄噸寤哄悗鐨勬寚绾归兘鏄?鏂?鐨勶紝姣斿嚭鏉ユ案杩滄槸 0锛堢涓€鐗堝氨鏄繖涔堟妸鑷繁缁曡繘鍘荤殑锛?     * 鐐瑰嚮鍚?backtround 鏄庢槑鍙樹簡锛岃剰鍖哄嵈绠楁垚"娌″彉鍖?锛夈€?     * 蹇収鍙湪涓婁竴娆?render 涔嬪悗鎷嶁€斺€旈偅鏃跺畠鎵嶄唬琛?灞忓箷涓婄幇鍦ㄧ敾鐫€鐨勯偅涓牱瀛?锛?     * 涔熸鏄噸寤哄悗瑕佹嬁鏉ュ姣旂殑鏃х姸鎬併€?*/

    /*
 * 阶段10：先把旧树里各容器的滚动位置记下来（下面这行会把 p->map 换成新树的）
 */
    scroll_state_save(p);

    document::ptr rebuilt =
        mini_ele::lexbor_build_document(p->lex, p->cont, litehtml::master_css, {}, &p->map,
                                        p->cont->base_dir);
    if(!rebuilt)
    {
        std::fprintf(stderr, "[page] 浜嬩欢鏀逛簡 DOM 浣嗛噸寤哄け璐ワ紝淇濈暀鏃ф覆鏌撴爲\n");
        return 0;
    }

    p->doc       = rebuilt;
    p->over_node = nullptr; /* 鏃х殑 litehtml 鍏冪礌鍏ㄩ儴浣滃簾锛屾偓鍋滅姸鎬佽閲嶆柊鍒ゅ畾锛?                             * down_node 鏄?Lexbor 鑺傜偣銆侀噸寤哄悗渚濇棫鏈夋晥锛屼繚鐣欏畠鎵嶈兘鍒ゅ畾 click */

    /* 闃舵17 绗崄涓冪墖锛?*涓嶅啀娓呯┖鍖呰瀵硅薄缂撳瓨**銆俁eact 鎶?fiber 鎸囬拡浠?`__reactFiber$鈥
     * 涔嬬被鐨勫睘鎬х洿鎺ユ寕鍦?DOM 鍖呰瀵硅薄涓婏紱姣忔閲嶅缓閮芥崲鏂板寘瑁呭璞★紝鐐瑰嚮鏃?React 鎵句笉鍒?     * 鐩爣 fiber锛屼簨浠跺氨闈欓粯涓嶈Е鍙戯紙Vue 涓嶅彈褰卞搷锛屽洜涓哄畠涓嶄緷璧栧寘瑁呭璞¤韩浠斤級銆?     * Lexbor 鍒犻櫎鑺傜偣鍙槸浠庣埗閾炬憳涓嬫潵锛岃妭鐐瑰唴瀛橀殢鏂囨。鐢熷懡鍛ㄦ湡鍥炴敹锛屽洜姝や繚鐣欐槧灏勬槸瀹夊叏鐨勩€?*/

    /*
 * 顺序很关键：**先 render 再夹滚动**。刚建出来的 document 高度还是 0，
 * 如果先夹取，max_scroll 会算成 0，把 JS 刚设的 scrollTop 打回 0（阶段7 实测踩到）。
 * 滚动不影响布局，所以 render 之后再夹不用重新排一次。
 */
    p->doc->render((pixel_t) p->width);
    prune_dead_map(p);
    scroll_state_restore(p);
    /*
 * 阶段50：DOM 重建后同步子帧树——新增/删除 iframe、改 src/srcdoc/sandbox
 * 都在这里落地；子帧结构不参与父页布局，所以放在 render 之后即可。
 */
    sync_iframes(p);

    int max_scroll = (int) p->doc->height() - p->height;
    if(max_scroll < 0) max_scroll = 0;
    if(p->scroll_y > max_scroll) p->scroll_y = max_scroll;
    p->cont->scroll_y = p->scroll_y;

    /*
 * 重建把悬停状态清掉了。指针没动、没有新的 motion，就得按最后位置重新判一次，
 * 否则 :hover 与手型光标在"定时器改 DOM"的页面上会一直是死的
 */
    if(p->has_mouse)
    {
        p->doc->on_mouse_over((pixel_t) p->last_mx, (pixel_t) (p->last_my + p->scroll_y), (pixel_t) p->last_mx,
                              (pixel_t) p->last_my, [p](const position &box) { dirty_doc_box(p, box); });
        p->over_node = hit_node(p, p->last_mx, p->last_my, p->doc->get_over_element().get());
    }

    /*
 * 整棵重建 = 所有元素坐标都可能变，但**画面上真的变了的地方**通常只有几个盒子。
 * 阶段8：按快照 diff 只标那块脏区；没变化就连重绘都省掉（返回 0）。
 */
    int need = dirty_from_diff(p);
    snap_take(p); /* 鏂板竷灞€鎴愪负涓嬩竴娆℃瘮杈冪殑鍩虹嚎 */

    /*
 * 阶段15 第二片：滚动之后又发生了 DOM 变化 —— blit 的前提没了。
 * 原来的像素是"滚动之前的画面"，里面没有这次变化；而 dirty_from_diff 标出的盒子
 * 因为 dirty_full 已经立起来被丢掉了（老整屏路径不需要它们，现在需要）。
 * 这里直接退回整屏重绘，别拿"搬像素 + 补条"去赌那几十个像素错位。
 */
    if(need && p->dirty_scroll)
    {
        p->dirty_scroll = 0;
        p->dirty_full   = 1;
    }
    return need;
}

/* ------------------------------ 闃舵10锛氬厓绱犵骇婊氬姩锛坥verflow 瀹瑰櫒锛?------------------------------ */

/*
 * 一个容器滚完之后要做三件事：只脏它自己的盒子、通知 JS、让 JS 改的 DOM 生效。
 * 为什么脏盒子用 get_placement()：容器自己的位置不会因为"自己内部滚动"而变
 * （变的是它里面的子元素，绘制时按 scroll_view 的偏移裁剪后重画）。
 * 为什么 scroll 事件不冒泡：浏览器里元素的 scroll 不会冒到 document，冒了会让
 * "监听 document scroll"的代码以为整页在滚（见 R34）。
 */
static void after_elem_scroll(page *p, const std::shared_ptr<element> &el, lxb_dom_node_t *node)
{
    if(!p || !el) return;

    position box = el->get_placement(); /* 文档坐标 */
    int x0 = (int) box.x, y0 = (int) box.y - p->scroll_y;
    int x1 = x0 + (int) box.width, y1 = y0 + (int) box.height;
    /*
 * 边缘留 2 px，与 R31 同口径（容器边界上同样有抗锯齿溢出）
 */
    x0 -= 2;
    y0 -= 2;
    x1 += 2;
    y1 += 2;

    long area = (long) (x1 - x0) * (long) (y1 - y0);
    if(area > (long) p->width * (long) p->height * 6L / 10L)
    {
        dirty_all(p, "瀹瑰櫒婊氬姩锛堣寖鍥磋繃澶э級");
    } else
    {
        dirty_union_view(p, x0, y0, x1, y1);
    }

    ++p->scroll_count;
    if(p->scroll_count <= 3 || (p->scroll_count % 64) == 0)
    {
        std::fprintf(stderr, "[page] 瀹瑰櫒婊氬姩 #%d锛氳剰鍖?%d,%d %dx%d\n", p->scroll_count, x0, y0, x1 - x0,
                     y1 - y0);
    }

    /*
 * 快照重拍：容器里的子元素位置已经变了，但**画面马上就会被这块脏区补上**，
 * 所以此刻的树就是"即将画出来的样子"。不重拍的话，下一次（比如监听器改文字触发的）
 * 重建会拿滚动前的旧坐标做基线，diff 会报"20 个盒子全动了"退成整屏重绘（阶段10 实测）。
 */
    snap_take(p);

    if(p->js && node && p->scroll_depth < 2)
    {
        p->scroll_depth++;
        mini_ele::js_dispatch_scroll(p->js, node);
        p->scroll_depth--;
        rebuild_if_dirty(p);
    }
}

/*
 * JS 读元素滚动位置：0 = 纵向；不是滚动容器 / 找不到元素都返回 -1（JS 层按 0 交回）。
 * 注意别用 element::v_scroll(0) 当读接口——它是"滚多少"的动作，不是"滚到哪了"的状态，
 * 传 0 永远返回 0。真实偏移在 render_item 上（scroll_view::get_top / get_left）。
 */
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

/*
 * JS 写元素滚动位置：绝对值 → 增量交给 v_scroll/h_scroll（夹取在 litehtml 的 scroll_view 里），
 * 真的动了才标脏 + 派发 scroll（和浏览器一致：设到同一个值不发事件）。
 */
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
        /*
 * 到边界，或者这个元素压根不是 overflow 容器。和浏览器一样静默夹取，
 * 但头几次打一句，免得 JS 作者以为"设了没反应"是 bug
 */
        if(p->elem_scroll_warn < 3)
        {
            std::fprintf(stderr,
                         "[page] scroll%s 鍐欎笉鍔細鐩爣 %d锛屽綋鍓?%d锛堝厓绱犱笉鏄?overflow:auto/scroll 瀹瑰櫒锛屾垨宸插埌杈圭晫锛塡n",
                         horizontal ? "Left" : "Top", value, cur);
            ++p->elem_scroll_warn;
        }
        return;
    }
    after_elem_scroll(p, el->shared_from_this(), node);
}

/*
 * 阶段11：一个容器的**最大滚动位置**（内容尺寸 - 视口尺寸）。
 * litehtml 的 scroll_view 有 get_max_v_scroll/h_scroll，但 m_scroll_view 是 protected、
 * render_item 没把它露出来（R1 不能改库源码）。可 v_scroll/h_scroll **自带夹取并返回实际
 * 移动量**，于是"滚到极远再滚回来"就能拿到精确上界：两次调用严格互逆（m_top 精确回到原值），
 * 期间不触发重绘、不发事件、不拍快照。不是滚动容器时 v_scroll 恒返回 0，上界就是 0。
 */
static int scroll_max_of(render_item &ri, int horizontal)
{
    int     cur   = horizontal ? (int) ri.get_scroll_left() : (int) ri.get_scroll_top();
    pixel_t far   = (pixel_t) (1 << 24);
    int     moved = horizontal ? (int) ri.h_scroll(far) : (int) ri.v_scroll(far);
    if(moved != 0) horizontal ? ri.h_scroll((pixel_t) (-moved)) : ri.v_scroll((pixel_t) (-moved));
    return cur + moved;
}

/*
 * offsetParent：最近的定位祖先（position != static），或 body / table-cell。
 * fixed 元素和 body/html 自己没有 offsetParent。
 */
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

/*
 * 阶段11：元素几何。client/offset 直接取布局盒子（litehtml 的 m_pos 就是它自己的滚动视口，
 * 所以 scrollHeight = clientHeight + 最大滚动 与 v_scroll 的夹取口径**自洽**：滚到底时
 * scrollTop + clientHeight 一定等于 scrollHeight）。offsetLeft/Top 相对 offsetParent 的
 * 外边框（浏览器口径），getBoundingClientRect 另走文档坐标（js_metric_doc_*）。
 * 已知近似：overflow:hidden / visible 的元素没有 scroll_view，scrollHeight 只能交回盒子高度
 * （浏览器那边会给出内容高度，本工程没有"内容尺寸"的公开接口）。
 */
static int host_elem_metric(void *user, lxb_dom_node_t *node, int which)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->doc || !node) return -1;
    /*
 * React/Ant 的 portal 子树是刚 append 进来的：此刻 litehtml 还停在上一帧的树，
 * getBoundingClientRect 会读成全 0。浏览器是同步布局，这里也先把脏树重建掉。
 */
    rebuild_if_dirty(p);
    litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, node);
    if(!el) return -1;
    std::shared_ptr<render_item> ri = el->get_render_item();
    if(!ri) return -1;

    const int cw = (int) ri->pos().width;
    const int ch = (int) ri->pos().height;
    /*
 * litehtml 的 pos() 是 content-box；浏览器 getBoundingClientRect()/offsetWidth 是 border-box，
 * clientWidth 是 padding-box。之前三者都直接交 content-box，带 padding 的卡片/输入框
 * 位置会偏、高度会少一截，组件库据此算弹层位置就会错位。
 */
    const margins &pad = ri->get_paddings();
    const margins &bor = ri->get_borders();
    const position placement = ri->get_placement();
    const int border_left = (int) placement.x - (int) pad.left - (int) bor.left;
    const int border_top  = (int) placement.y - (int) pad.top - (int) bor.top;
    const int border_w    = cw + (int) pad.width() + (int) bor.width();
    const int border_h    = ch + (int) pad.height() + (int) bor.height();
    const int padding_w   = cw + (int) pad.width();
    const int padding_h   = ch + (int) pad.height();
    /* canvas 鍏冪礌锛歭itehtml 涓嶆妸瀹冨綋鏇挎崲鍏冪礌鎺掞紝甯冨眬鐩掔粡甯告槸 0x0锛堥〉闈㈢殑 canvas
     * 鍙堟槸鑴氭湰 append 鐨勶紝娌℃湁 width/height 灞炴€э級锛屼簬鏄?canvas.clientWidth /
     * clientHeight 璇绘垚 0銆傛祻瑙堝櫒閲岃繖涓€姝ヤ竴瀹氶潪 0锛圕anvas 榛樿 300x150銆佹樉寮?     * width/height 鐩存帴鐢熸晥锛夛紝鑰?3D 绀轰緥鐢?clientWidth/clientHeight 绠?aspect锛?     * 璇诲埌 0 灏变細鎶婃姇褰辩煩闃电畻鎴?NaN銆佹暣甯т粈涔堥兘涓嶇敾銆傝繖閲岄€€鍥炵敾甯冧綅鍥惧昂瀵搞€?*/
    int client_w_fb = padding_w, client_h_fb = padding_h;
    if((padding_w <= 0 || padding_h <= 0))
    {
        /* 娴忚鍣ㄩ噷 canvas 鐨?clientWidth 鏉ヨ嚜 CSS 灏哄锛坅quarium 鏄?width/height:100%锛夛紝
         * 涔熷氨鏄埗瀹瑰櫒鐨?padding-box銆俵itehtml 涓嶇粰 canvas 鎺掔洅锛屼簬鏄厛鐪嬬埗鐩掞紝鏈€鍚庢墠閫€鍥炰綅鍥惧昂瀵搞€?*/
        int parent_w = 0, parent_h = 0;
        if(litehtml::element *par = el->parent().get())
        {
            if(std::shared_ptr<render_item> pri = par->get_render_item())
            {
                const position &pb = pri->get_placement();
                if((int) pb.width > 0 && (int) pb.height > 0)
                {
                    parent_w = (int) pb.width;
                    parent_h = (int) pb.height;
                }
            }
        }
        if(mini_ele::canvas_entry *ce = mini_ele::canvas_for(node))
        {
            if(padding_w <= 0) client_w_fb = parent_w > 0 ? parent_w : mini_ele::canvas_width(ce);
            if(padding_h <= 0) client_h_fb = parent_h > 0 ? parent_h : mini_ele::canvas_height(ce);
        }
        else
        {
            if(padding_w <= 0 && parent_w > 0) client_w_fb = parent_w;
            if(padding_h <= 0 && parent_h > 0) client_h_fb = parent_h;
        }
    }

    /*
 * offsetLeft/Top 是相对 offsetParent 的布局位置，不是文档坐标，也不含 transform 的视觉位移。
 * 组件库会用 `selected.offsetLeft` 算滑块/游标位移；之前直接给文档 x，设置面板滑动后
 * 拿到的还是屏幕坐标（Element Plus 的 segmented 因此把滑块 translate 到视口外）。
 */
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
    case mini_ele::js_metric_client_width: return client_w_fb;
    case mini_ele::js_metric_client_height: return client_h_fb;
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

/*
 * offsetParent 的 DOM 节点版本，给 JS 层的 `element.offsetParent` 用。
 */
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

/*
 * 阶段14：canvas 画完一下 → 只把这个元素的盒子标脏。
 * 这里**不建树、不置 dirty**：画布每帧都在变，重建渲染树会把 60fps 变成个位数。
 * 盒子取布局给出的文档坐标（pos()），减滚动偏移换成视口坐标；
 * 画布还没有 render_item（比如 CSS 里 display:none）时什么都不做——反正也看不见。
 */
static void host_invalidate_node(void *user, lxb_dom_node_t *node)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->doc || !node) return;

    p->canvas_pending = 1;

    litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, node);
    if(!el) return;
    std::shared_ptr<render_item> ri = el->get_render_item();
    if(!ri) return;

    const position &box = ri->get_placement(); /* 鏂囨。鍧愭爣锛沺os() 瀵?canvas 涓嶅彲闈狅紝瑙?draw_canvases */
    if((float) box.width <= 0.0f || (float) box.height <= 0.0f)
    {
        /* 甯冨眬娌＄粰 canvas 鐩掑瓙锛堝昂瀵告槸鑴氭湰閲屽悗璁剧殑锛夋椂锛岀敤鐢诲竷鍍忕礌灏哄褰撳睆骞曠洅锛?         * 鍜?draw_canvases 鐨勫厹搴曚繚鎸佷竴鑷达紱鍚﹀垯杩欓噷鐩存帴杩斿洖锛岃剰鍖烘案杩滄爣涓嶄笂锛?         * 鍔ㄧ敾甯х収鐢诲嵈娌′汉閲嶇粯锛岀獥鍙ｅ氨鍋滃湪涓€寮犻粦鍥句笂銆?*/
        mini_ele::canvas_entry *ce = mini_ele::canvas_for(node);
        int                     cw = ce ? ce->w : 0, ch = ce ? ce->h : 0;
        if(cw <= 0 || ch <= 0) return;
        /* 浣嶇疆浠嶇劧鐢ㄥ厓绱犺嚜宸辩殑鏀剧疆鐐癸紙瀹藉害涓?0 鏃?x/y 鏄湁鏁堢殑琛屽唴浣嶇疆锛夛紝
         * 灏哄鐢ㄧ敾甯冨浐鏈夊昂瀵糕€斺€斿拰 draw_canvases 鐨?attr_size 鍒嗘敮淇濇寔涓€鑷淬€?*/
        int bx = (int) box.x;
        int by = (int) box.y - p->scroll_y;
        dirty_union_view(p, bx, by, bx + cw, by + ch);
        return;
    }

    int x0 = (int) box.x;
    int y0 = (int) box.y - p->scroll_y;
    dirty_union_view(p, x0, y0, x0 + (int) box.width, y0 + (int) box.height);
}

/*
 * 阶段15：`document.title = "…"` 的落点。
 * 只把文字存进 page::title，**这里不碰 SDL**（R2：页面层不认识窗口）。
 * 主循环每帧拿 page_title() 跟"上次设过的标题"比一次，变了才调 SDL_SetWindowTitle——
 * 比"改一次就回调一次 SDL"省事，也顺手覆盖了"脚本刚跑完标题就定下来"的载入路径。
 * 截断时裁到最后一个完整 UTF-8 字符（不能把中文字节劈两半，窗口标题会变乱码）。
 */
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
        /*
 * 往回退到字符起点：连续字节 10xxxxxx 不算起点
 */
        while(len > 0 && (text[len] & 0xC0) == 0x80) len--;
    }
    memcpy(p->title, text, len);
    p->title[len] = '\0';
}

/*
 * 阶段35：file:/// URL → Windows 路径；跨文档导航和文档级回退共用。
 * query/hash 不属于文件名，丢掉；%xx 还原；/ 转 \ 统一。
 */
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

/*
 * 阶段34：JS 跨文档导航 → 只记意图，不销毁页面。
 */
static int host_request_navigation(void *user, const char *url, int replace)
{
    page *p = static_cast<page *>(user);
    if(!p || !url) return 0;
    std::string u(url);
    const bool http_url = u.compare(0, 7, "http://") == 0 || u.compare(0, 8, "https://") == 0;
    if(!http_url && u.rfind("file:///", 0) != 0) return 0;

    if(http_url)
    {
        /*
 * 阶段37：HTTP 文档没有“本地路径”这道工序，URL 本身就是载入目标。
 */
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

/*
 * 阶段35：history 栈走到本页边界 → 记一笔 delta，主循环按标签的文档栈重建。
 */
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

/*
 * 阶段36/37：`<a target="_blank">` 接受本地文件和 http(s)。这里只记 URL，
 * 插标签/载入由主循环做；文件路径解码也在主循环，避免页面层维护两套分支。
 */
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

    /*
 * litehtml 的坐标是文档坐标，命中测试要先把滚动偏移加回来
 */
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

    /*
 * 阶段68：补上通用 mousemove。此前只派发 mouseover/out，页面里的拖拽
 * （canvas 旋转、自定义滑块）收不到移动。冒泡由 js_dispatch 处理。
 */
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

/*
 * 阶段17 第十二片：这两个辅助定义在编辑块（更后面），双击选行要先声明。
 */
static size_t line_start_of(const std::string &s, size_t caret);
static size_t line_end_of(const std::string &s, size_t caret);
static std::string input_value(lxb_dom_node_t *n);
static int         caret_clamp(int caret, size_t len);

int page_mouse_down(page_t *p, int x, int y, int button)
{
    if(!p || !p->doc) return 0;

    /*
 * 阶段50：先看是不是点在子帧滚动条上。命中就由父页接管拖动，不把事件
 * 投给子页（子页根本不知道这条 overlay 滚动条的存在）。
 */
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

    /*
 * 阶段16 第二片：浏览器"点进输入框"是两条默认动作——聚焦 + 按点击的 x 定光标。
 * 顺序很重要：先聚焦（里面会走 edit_begin，把光标放到末尾），再按 x 覆盖掉，
 * 否则点进一个已有内容的框会永远落到末尾（阶段16 第一片就是那个现场）。
 * 点到输入框以外则失焦（浏览器在 mousedown 阶段就 blur，不等 mouseup）。
 */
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

/*
 * 阶段17 第十二片：双击选词 / 三击选行。只有编辑框里有意义；其他地方保持普通点击。
 */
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

    /*
 * 按下与抬起落在同一个节点上才算 click（和浏览器一致；拖出去再松手不算）。
 * 阶段16 第二片补一条：点进 `<input>` 时按下/抬起可能分别命中"元素"与"它内部的文本节点"，
 * 节点指针不同但仍是同一个输入框 —— 真实浏览器按"最近的公共祖先"判定，这里比到 input 祖先。
 */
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
    /*
 * 滚动后原来悬停的元素可能已经不在鼠标下，交给下一次 mouse_move 重新判定
 */
    p->over_node = nullptr;
    /*
 * 整屏内容都平移了，脏区只能给全屏；但标成"可搬"——
 * 下一帧 page_render_dirty 会先把像素按位移搬一次，再补露出来的那一条
 */
    dirty_all_scroll(p);

    /*
 * 阶段7：通知 JS（scroll 事件在 document 上是冒泡终点，所以 document.addEventListener("scroll")
 * 能收到）。回调里可能改 DOM，也可能再改 scrollTop——深度挡一层防互相触发
 */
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

/*
 * 阶段15：把滚动位置设成绝对值（重载/切页后恢复位置用）。
 * 走 page_scroll 的增量接口，夹取、标脏、给 JS 派发 scroll 全在那一处，不重复实现第二套。
 */
void page_scroll_to(page_t *p, int y)
{
    if(!p || !p->doc) return;
    if(y < 0) y = 0;
    page_scroll(p, y - p->scroll_y); /* 已经在目标位置时它自己返回 0，不白标脏 */
}

/*
 * 阶段7：滚轮。先把 wheel 事件投给 JS（目标 = 当前悬停元素，没有就投给 document），
 * 回调里 preventDefault 了就不滚——和浏览器一致。
 * 目标为什么用 over_node：滚轮自带坐标，但"这个坐标下是哪个元素"要靠 litehtml 命中一次；
 * 没有 motion 的滚轮（自动化脚本）没有 over_node，此时退化成滚 document（不做命中测试，
 * 免得把悬停状态搞脏，R24 的只读精神）。
 */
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

    /*
 * 阶段9/10：先问 litehtml——指针下有没有"能吃掉这次滚动"的 overflow 容器。
 * 命中规则和 litehtml 的 document::on_scroll() 一字不差：从指针点出发找最内层
 * is_v_scrollable(dy) 的盒子。**这里没用 on_scroll() 的原因**：它只回被滚盒子的
 * placement，不回元素；阶段10 要给 JS 派发 scroll 事件，必须拿到元素本身
 * （才能反查节点）。所以自己调一次命中测试 + v_scroll，行为与 on_scroll 等价。
 */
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
                /*
 * 滚动后容器里的内容整体位移，悬停元素要重判（与整页滚动同一条规矩）
 */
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

/*
 * ---------------- 阶段12 第三片：单行输入框（值 / 光标 / 编辑） ----------------
 * litehtml **没有任何表单元素类**（deps 下 input/textarea/select 相关的 .cpp 一个都没有），
 * `<input>` 在它眼里就是个普通块盒。所以这里的取舍是：
 *   · value 只存在 DOM 的那个文本子节点里 —— 排版、换行、裁剪全交给 litehtml，引擎不自己画字；
 *   · 光标下标存在 page::edit_caret，光标线由引擎在绘制阶段补一条 2px 竖线（draw_edit_caret）；
 *   · `input` 事件在这里派发（冒泡），`change` 在"离开输入框且值变过"时派发；
 *   · 不做选区、不做 IME、不做多行、不做密码框的圆点（都明确划到后面）。
 * 光标**不闪**：闪烁要靠定时器每 500ms 重画一次，与"空闲不重绘"的省电口径冲突，
 * 而且自检里会变成一堆假脏区。真闪留给阶段15。
 */
static bool node_is_input(lxb_dom_node_t *n)
{
    return n && (mini_ele::lexbor_node_tag_is(n, "input") || mini_ele::lexbor_node_tag_is(n, "textarea"));
}

/*
 * 阶段17 第十二片：`contenteditable` 也进编辑链。`contenteditable=""` / `true` / `plaintext-only`
 * 都算可编辑（与浏览器一致）；`false` 不算。派生的 `isContentEditable` 还没做。
 */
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

/*
 * 向上找最近的编辑元素：命中的可能是元素自己，也可能是它内部的文本节点/后代。
 * 限 12 层防环（DOM 树是树，正常 3~4 层就到顶了）。
 */
static lxb_dom_node_t *input_ancestor(lxb_dom_node_t *n)
{
    int guard = 0;
    for(lxb_dom_node_t *it = n; it && guard < 12; it = mini_ele::lexbor_node_parent(it), guard++)
        if(node_is_editable(it)) return it;
    return nullptr;
}

/*
 * 编辑框当前的值（== DOM 文本）。非编辑元素返回空串，和浏览器 element.value 一致。
 */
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

/*
 * ---------------- 阶段16 第一片：UTF-8 码点下标 ----------------
 * 光标下标是**字节偏移**（插入/删除都直接用 std::string 的字节偏移，最省事），
 * 但"挪一格""删一个字符"必须按**码点**走，否则中文按一下退格只删掉三分之一个字。
 * JS 那边（selectionStart/setSelectionRange）看到的是**码点下标**——浏览器给的是 UTF-16 码元，
 * 只有增补平面（emoji 这类）两者才不同，这一版不处理，写进 R47。
 */
static int u8_len(unsigned char c)
{
    if(c < 0x80) return 1;
    if((c & 0xE0) == 0xC0) return 2;
    if((c & 0xF0) == 0xE0) return 3;
    if((c & 0xF8) == 0xF0) return 4;
    return 1; /* 非法起头字节按 1 走，宁可多删一个字节也不死循环 */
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

/*
 * 阶段17 第十二片：多行的行列换算（只按 '\n' 切，不做软换行——litehtml 的换行位置这里拿不到）。
 */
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

/*
 * 本行内从行首到 caret 有多少个码点（列号）。
 */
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

/*
 * 上一个/下一个硬换行的同列位置。没有上一行/下一行就返回原 caret（浏览器也是这个行为）。
 */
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

/*
 * ---------------- 阶段16 第二片：选区（锚点 + 活动端） ----------------
 * 只存一个锚点（字节下标），活动端复用 edit_caret —— "Shift 扩选后缩回原处"就自然退化。
 * 起止都按**字节**，对外的码点换算只在 JS 钩子与测试只读接口里做。
 */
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

/*
 * 把输入框的盒子整块标脏（文档坐标 → 视口坐标）。框很小，比算两次光标位置便宜。
 */
static void dirty_edit_box(page *p)
{
    if(!p || !p->edit_node || !p->doc) return;
    litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, p->edit_node);
    if(!el) return;
    position box = el->get_placement();
    dirty_union_view(p, (int) box.x, (int) box.y - p->scroll_y, (int) (box.x + box.width),
                     (int) (box.y + box.height) - p->scroll_y);
}

/*
 * 焦点进入输入框：把值读进副本、光标放到末尾（浏览器点进空框是这样；点进有值的框按点击位置，
 * 那条路径在 page_mouse_down 里直接改 edit_caret，不走这里）。
 */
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

/*
 * 焦点离开输入框：值变过就派 change（浏览器在 blur 之前发 change）。
 */
static void edit_end(page *p, lxb_dom_node_t *node)
{
    if(!p || !node || node != p->edit_node) return;
    if(p->edit_changed && p->js && node_is_input(node)) mini_ele::js_dispatch_simple(p->js, node, "change");
    /*
 * 光标线是"引擎补画"的像素，离开时如果不把旧框标脏，那条 2px 竖线会留在屏幕上
 * （窗口态实测撞到：Tab 已切到下一个框，旧框末尾还挂着光标）。
 */
    dirty_edit_box(p);
    p->edit_node    = nullptr;
    p->edit_changed = 0;
    p->edit_sel_anchor = -1;
    p->edit_preedit.clear();
    p->preedit_sel_start = p->preedit_sel_len = -1;

}

/*
 * 阶段17 第十二片：输入约束。`disabled` / `readonly` 阻止任何修改（光标仍可进、可选中）；
 * `maxlength` 按**码点**计数（浏览器按 UTF-16 码元，emoji 会差 1，与 selectionStart 同一条边界）。
 */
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

/*
 * 这次插入 / 替换之后会不会超过 maxlength。add 是"新增的码点数"，del 是"先被删掉的码点数"。
 */
static bool edit_over_max(lxb_dom_node_t *n, const std::string &val, size_t del, int add)
{
    int max = edit_maxlength(n);
    if(max < 0) return false;
    int after = u8_count(val) - (int) del + add;
    return after > max;
}

/*
 * 文本度量：content box 左边、首行文字的顶、字体行高、字体句柄。
 * 光标、选区、点击落点、IME 组合串**四处都要同一套数**，所以抽成一个结构，
 * 免得每处都抄一遍 padding/border/font_metrics（抄错一处就是 2px 的错位）。
 */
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

    /*
 * get_placement() 给的是**内容盒**（litehtml 的 element::m_pos 在布局结束时已经是内容
 * 位置），边框与内边距都在外面。这里一度又加了一遍 border + padding，结果光标整体
 * 右偏 8px、选区块落在文字末尾右边的空白里——对着 stage16b_mark 的标尺才看出来。
 * 内容是"内容盒"，所以下面三行直接用 box，不再补 border/padding。
 */

    int content_h = (int) box.height;
    int fh        = (int) css.get_font_metrics().height;
    if(fh <= 0) fh = (int) css.get_font_size();
    if(fh <= 0) fh = 14;

    m.font      = css.get_font();
    m.content_x = (int) box.x;
    std::string cur = input_value(p->edit_node);
    if(cur.find('\n') != std::string::npos)
        m.text_y = (int) box.y; /* 多行：第一行贴内容盒顶部，不按单行垂直居中 */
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

/*
 * 光标线的位置（**文档坐标**）：content box 左边 + 前缀文本宽度，垂直居中。
 * 字体句柄与度量都是 litehtml 自己算好的（element::css() 是公开的，R1 不碰源码）。
 */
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

/*
 * 点击 x → 最近的码点边界（字节下标）。做法是量每个前缀的宽度、取 |x - 边界x| 最小的那个。
 * 单行输入框最多几十个字符，O(n²) 次 text_width 在这个量级上不值得优化；
 * 换成"按平均字宽估一个字符"反而会在中英混排时偏一两个字。
 */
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

/*
 * 选区底色。像素格式 0xAABBGGRR（低字节 R），取 #A8D4FF 那种浅蓝：比浏览器默认的
 * 系统高亮淡一档，压住白底又不会盖掉黑字（本工程不做 alpha 混合，只能挑个中间色）。
 */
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

    /*
 * 底色铺在**文字之上**（这一版没有 alpha 混合，也没法在文字之前插一层），
 * 所以铺完必须把被盖住的这一段重新画一遍，否则选中的字会整段消失。
 * 浏览器"高亮在字后面"的观感靠的就是这一步：底色 + 一次同色重绘。
 */
    if(m.font)
    {
        render_font_metrics fm{};
        render_font_get_metrics((render_font_t *) m.font, &fm);
        std::string sel = val.substr(lo, hi - lo);
        render_draw_text(ctx, (render_font_t *) m.font, sel.c_str(), x1, vy + fm.ascent, 0xFF37291Fu);
    }
}
/*
 * 绘制阶段补光标：2px 竖线。只在"焦点正落在这个输入框"时画。
 * 阶段16：IME 组合串也画在这里——光标处铺一层白底盖住后面的正文（这一版不做"文字右移"），
 * 组合串带下划线，光标落在组合串内的选区起点上。这样拼音/候选字看得见，位置也贴着真实字符。
 * 阶段16 第二片：先铺选区底色再画光标，两段像素都在同一套度量里算。
 */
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
        if(w <= 0) w = (int) p->edit_preedit.size() * 8; /* 没字体句柄时的兜底宽度 */

        render_fill_rect(ctx, x, vy, w + 4, h, 0xFFFFFFFFu);
        if(f)
        {
            render_font_metrics m{};
            render_font_get_metrics(f, &m);
            render_draw_text(ctx, f, p->edit_preedit.c_str(), x + 1, vy + m.ascent, 0xFF37291Fu);
        }
        render_fill_rect(ctx, x, vy + h - 1, w + 4, 1, 0xFFE2904Au); /* 下划线 #4A90E2 */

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

/*
 * 一个按键对输入框的**默认动作**（浏览器里这层在 keydown 派发完之后才做）：
 * Backspace/Delete 删**一个码点**、方向键与 Home/End 按码点移光标。
 * 可打印字符仍然从这里插一次，但**真正的字符以 TEXT_INPUT 为准**（见 page_text_input 的去重）——
 * 按键那边只有"小写名字"（SDLK_Z 一律给 "z"），Shift 打大写要靠 TEXT_INPUT 纠正。
 * 返回 1 表示值变了（调用方据此重建渲染树）。Ctrl/Alt/Meta 组合不插字（留给外壳快捷键）。
 */
static int edit_apply_key(page *p, const char *key, int mods)
{
    if(!p || !p->edit_node || p->edit_node != p->focus_node || !key) return 0;

    std::string val   = input_value(p->edit_node);
    size_t      caret = (size_t) caret_clamp(p->edit_caret, val.size());
    bool        changed = false, moved = false;
    bool        shift   = (mods & 1) != 0;

    /*
 * Ctrl+A = 全选。它不是"插字"，所以要在"Ctrl 组合一律放行给外壳"那道闸之前处理；
 * 外壳自己的 Ctrl+A 没用（选中全部文本是编辑框的地盘，和浏览器一致）。
 */
    if((mods & 2) && !(mods & (4 | 8)) && (key[0] == 'a' || key[0] == 'A') && key[1] == '\0')
    {
        if(!val.empty() && (p->edit_sel_anchor != 0 || p->edit_caret != (int) val.size()))
        {
            p->edit_sel_anchor = 0;
            p->edit_caret      = (int) val.size();
            dirty_edit_box(p);
            return 1; /* 值没变，但画面变了（选区要画出来） */
        }
        return 0;
    }

    /*
 * 其余 Ctrl/Alt/Meta 组合留给外壳快捷键（R28 口径）
 */
    if(mods & (2 | 4 | 8)) return 0;

    size_t sel_lo = 0, sel_hi = 0;
    bool   has_sel = edit_sel_range(p, val, &sel_lo, &sel_hi);
    bool   can_edit = !edit_readonly(p->edit_node);
    bool   multiline = mini_ele::lexbor_node_tag_is(p->edit_node, "textarea") ||
                       node_is_contenteditable(p->edit_node);

    /*
 * Shift+移动 = 扩选：第一次按下时把锚点钉在当前光标上，之后活动端跟手走。
 * 不按 Shift 移动则清掉锚点（和浏览器"松手后再点方向键就取消选区"一致）。
 */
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
            /*
 * 有选区时按一下左键：光标落到选区**左端**（浏览器口径），不是左移一格
 */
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
            val.erase(sel_lo, sel_hi - sel_lo); /* 有选区时打字=替换整段 */
            caret = sel_lo;
        }
        val.insert(caret, 1, key[0]);
        caret++;
        p->edit_key_char = (int) (unsigned char) key[0]; /* 给 TEXT_INPUT 去重用 */
        changed          = true;
    }

    if(!changed && !moved) return 0;

    p->edit_caret = (int) caret;
    if(!shift) p->edit_sel_anchor = -1;
    dirty_edit_box(p); /* 旧光标/旧选区那一块也得重画，整框标脏最省事 */

    if(!changed) return 0;

    p->edit_sel_anchor = -1;
    mini_ele::lexbor_node_set_text(p->edit_node, val.c_str(), val.size());
    p->edit_changed = 1;
    p->edit_preedit.clear(); /* 有字进来 = 组合已结束 */
    p->preedit_sel_start = p->preedit_sel_len = -1;
    if(p->js)
    {
        js_mark_dirty(p->js);
        mini_ele::js_dispatch_simple(p->js, p->edit_node, "input");
    }
    return 1;
}

/*
 * 阶段16 第一片：把一段已提交的文本插到光标处（SDL_EVENT_TEXT_INPUT 的落点）。
 * 这是**唯一**能插非 ASCII 的通道：中文/emoji/带音标的字母都从这里进 DOM。
 * 去重规则见上面 edit_apply_key 的注释：同一次按键会同时来 keydown 和 TEXT_INPUT，
 * 按键路径已经插过同一个字符时，这里只负责"把大小写纠正成 TEXT_INPUT 给的字符"。
 */
int page_text_input(page_t *p, const char *utf8)
{
    if(!p || !utf8 || !utf8[0]) return 0;
    if(p->active_frame && p->active_frame->child)
        return page_text_input(p->active_frame->child, utf8);
    if(!p->edit_node || p->edit_node != p->focus_node) return 0; /* 没有可编辑控件：不接 */
    if(edit_readonly(p->edit_node)) return 0;

    std::string val   = input_value(p->edit_node);
    size_t      caret = (size_t) caret_clamp(p->edit_caret, val.size());
    std::string ins(utf8);
    bool        multiline = mini_ele::lexbor_node_tag_is(p->edit_node, "textarea") ||
                            node_is_contenteditable(p->edit_node);
    if(!multiline)
    {
        /*
 * 单行输入框粘贴多行文本时，浏览器把换行丢掉（不是插进去）
 */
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
                return 0; /* 同一个字符：按键那边已经插好了，别再插一遍 */
            }
            /* 鍙槸澶у皬鍐欎笉鍚岋細灏卞湴鎹㈡垚 TEXT_INPUT 鐨勫瓧绗︼紝鍚屼竴娆℃寜閿笉鍙︽淳 input */
            std::fprintf(stderr, "[ime] 鎸夐敭缁欑殑鏄?'%c'锛孴EXT_INPUT 缁欑殑鏄?'%c' 鈫?鎸夊悗鑰呯籂姝ｅぇ灏忓啓\n", kc, tc);
            val[caret - 1] = (char) tc;
            mini_ele::lexbor_node_set_text(p->edit_node, val.c_str(), val.size());
            dirty_edit_box(p);
            if(p->js) js_mark_dirty(p->js);
            return 1;
        }
    }

    /*
 * 阶段16 第二片：有选区时，输入的第一件事是"把选中的那一段换掉"（浏览器即这样）。
 * 先做这一步再插，insert 落在删完之后的空档上，和"有选区时按键打字"同一条路子。
 */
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
    p->edit_preedit.clear(); /* 提交后组合串必须消失，否则拼音会一直挂在字段里 */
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

/*
 * IME 组合态：只记下来用于显示，**不写 DOM**（写进去 JS 的 input 里就会读到拼音）。
 * SDL 每次组合内容变化都会来一条；提交时系统先发一条空串，再发 TEXT_INPUT。
 */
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
        std::fprintf(stderr, "[ime] 缁勫悎涓?\"%s\"锛堥€変腑 %d,%d锛夆啋 鐢诲湪鍏夋爣澶勶紝涓嶅啓 DOM\n", t.c_str(),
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
    if(y) *y = cy - p->scroll_y; /* 文档坐标 → 视口坐标（SDL 要的是窗口坐标） */
    if(w) *w = 2;
    if(h) *h = ch;
    return 1;
}

/*
 * 阶段16 第二片：左键按住拖动 = 移动选区的**活动端**（锚点不动）。
 * 主循环在"左键还压着"的每次鼠标移动里调它（SDL_EVENT_MOTION 的 state 带左键位）。
 * 第一次拖进来时锚点还空着，就钉在当前光标上——和浏览器"按下那一刻就是锚点"同义，
 * 因为按下那一下已经把光标定到落点了。
 */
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
    /*
 * 阶段68：拖动中也派发 mousemove。优先投给按下时的节点，模拟浏览器的
 * 隐式指针捕获——canvas 上按住拖出画布也能继续收到事件。
 */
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

/*
 * 测试用只读：当前选区的码点区间（起 <= 止）。没有选区/不在编辑态返回 0。
 */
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

/*
 * 测试用只读：把选区原文拷进 out（UTF-8），返回字节数。没有选区返回 0。
 */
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

/*
 * 阶段17 第十五片：页面级 Selection 的纯文本。编辑框没有选区时才轮到它。
 */
int page_selection_text(page_t *p, char *out, int cap)
{
    if(!p || !p->js) return 0;
    return mini_ele::js_selection_text(p->js, out, cap);
}

/*
 * ---------------- 阶段12 第二片：焦点链 ----------------
 * 焦点只存一个指针（page::focus_node），没有栈、没有顺序组、没有 inert。
 * 换焦点时派发 blur（旧的）/ focus（新的），**都不冒泡**。
 * 监听器里再调 focus() 会造成同步重入：浏览器把这类调用排到事件循环里，这里用 g_focus_depth
 * 挡住——重入那次只改指针、不再发事件，避免"blur 里 focus 别的元素"时事件套娃。
 * 换焦点本身不产生脏区（引擎不画 focus 环），脏区只来自监听器自己改的样式/DOM。
 */
static int g_focus_depth = 0;

static int page_focus_set(page *p, lxb_dom_node_t *node)
{
    if(!p || node == p->focus_node) return 0;

    lxb_dom_node_t *old = p->focus_node;
    p->focus_node       = node;

    /*
 * 阶段12 第三片：编辑态跟着焦点走。change 在 blur 之前发（浏览器顺序），
 * 而且**重入时也要换编辑态**——虽然发不了事件，指针不能留在旧输入框上。
 */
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

/*
 * 阶段12 第三片：JS 侧 element.value / selectionStart 的两个钩子。
 * 值的真源永远是 DOM 文本子节点，所以 set_value 要同时改 DOM、置脏、夹光标。
 */
static size_t host_get_value(void *user, lxb_dom_node_t *node, char *out, int cap)
{
    (void) user;
    if(!node || !node_is_input(node)) return 0;
    std::string v = input_value(node);
    if(cap <= 0) return v.size(); /* 两段式读取的第一步：只要长度 */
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
    if(old == text) return; /* 没变就不动 DOM，免得白重建一整棵渲染树 */

    mini_ele::lexbor_node_set_text(node, text, std::strlen(text));
    int len = (int) std::strlen(text);
    if(node == p->edit_node)
    {
        /*
 * 程序化赋值时把光标与组合态一起收拾干净：值都换了，旧光标/旧拼音没有意义
 */
        p->edit_caret = caret_clamp(p->edit_caret, (size_t) len);
        p->edit_preedit.clear();
        p->preedit_sel_start = p->preedit_sel_len = -1;
        p->edit_key_char = 0;
        dirty_edit_box(p);
    }
    /*
 * 程序化赋值也要重建，否则画面停在旧文字上；但**不派 input 事件**（浏览器同口径）。
 */
    if(p->js) js_mark_dirty(p->js);
}

static int host_get_caret(void *user, lxb_dom_node_t *node)
{
    page *p = static_cast<page *>(user);
    if(!p || !node) return -1;
    /*
 * 阶段16：对外给**码点下标**（内部存的是字节下标）。中文一个字符占 3 字节，
 * 直接漏字节会让 JS 侧的"还能打几个字"之类统统对不上。
 */
    if(node == p->edit_node) return u8_cp_of_byte(input_value(node), (size_t) caret_clamp(p->edit_caret, input_value(node).size()));
    return -1; /* 不在编辑态：JS 层按"值末尾"处理 */
}

static void host_set_caret(void *user, lxb_dom_node_t *node, int caret)
{
    page *p = static_cast<page *>(user);
    if(!p || !node) return;
    if(node != p->edit_node)
    {
        /*
 * 没在编辑这个框：按浏览器口径先不抢焦点，只把光标记下来是做不到的（没有槽位）——
 * 这里直接忽略，JS 侧会读回"值末尾"，不会静默改坏别的东西。
 */
        return;
    }
    std::string v = input_value(node);
    int         old       = p->edit_caret;
    p->edit_caret = (int) u8_byte_of_cp(v, caret < 0 ? 0 : caret);
    if(old != p->edit_caret) dirty_edit_box(p);
}

/*
 * 阶段16 第二片：选区钩子。两端都换算成码点交给 JS（selectionStart/selectionEnd 的口径），
 * 写回时按码点找字节边界。**不在编辑态的节点返回 -1**：JS 层会把两端都当成"值末尾"，
 * 与"没点进来时读 selectionStart"的浏览器观感一致（真实浏览器给 0，这里沿用第一片的取舍）。
 */
static int host_get_sel(void *user, lxb_dom_node_t *node, int *start, int *end)
{
    page *p = static_cast<page *>(user);
    if(!p || !node) return -1;
    if(node != p->edit_node)
    {
        /*
 * 不在编辑态：两端都写 -1，让 JS 层知道"这不是一条选区读数"（写 0 会被当成
 * "光标在 0" —— 阶段16 第二片就是这么把 t2.selectionStart 读成 0 的）。
 */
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

/*
 * Tab / Shift+Tab 走一格。顺序取 DOM 文档顺序里"可 Tab"的元素（见桥接层的 collect_tabbables），
 * 到头回绕（浏览器在地址栏/UI 上回绕，这里只在页面内回绕——外壳没有可聚焦控件，不冲突）。
 * 当前焦点不在列表里（比如点了空白、或焦点元素被删了）时：正向从第一个开始、反向从最后一个开始。
 */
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

/*
 * 测试用只读：当前焦点元素的 id（`--selftest-js` 用它核对 Tab 真的挪了）。
 */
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

/*
 * 阶段12：键盘。事件目标取 `p->focus_node`（第二片起由焦点链维护），没有就投给 document 根
 * ——document 上的监听器一定会收到，元素上的监听器靠冒泡收到。回调改了 DOM 就重建（脏区由 diff 决定），
 * 返回 1 表示需要重绘。Tab 没被 preventDefault 时在这里走一格焦点（见下）。
 * 注意：外壳自己的快捷键（F5 / Ctrl+O / Ctrl+Q）在 main.c 里**先于**页面处理，
 * 页面 preventDefault 拦不住它们（与浏览器里"网页拦不住浏览器快捷键"同侧）。
 */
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

    /*
 * 阶段12 第二片：Tab 走焦点。浏览器语义——页面 preventDefault 了就不走。
 * 只认 keydown（keyup 上的 Tab 不挪焦点）。Shift 位 = 1 时反向。
 */
    int stepped = 0;
    if(down && !prevented && std::strcmp(key, "Tab") == 0) stepped = page_focus_step(p, (mods & 1) ? 1 : 0);

    /*
 * 阶段12 第三片：焦点落在 `<input>` 上时，keydown 派发完之后执行"插入/删除/移光标"的默认动作
 * ——顺序与浏览器一致（页面能先 preventDefault 拦掉）。keyup 不做动作，否则一次按键删两个字。
 */
    int edited = 0;
    if(down && !prevented && p->edit_node) edited = edit_apply_key(p, key, mods);

    int need = 0;
    if(rebuild_if_dirty(p)) need = 1;
    return (need > 0 || edited > 0) ? 1 : stepped;
}

/*
 * 阶段7：每帧推一次定时器（setTimeout / requestAnimationFrame）。
 * 返回 1 表示回调改了 DOM、已经重建渲染树；阶段8 起脏区由 diff 决定，不再是整屏。
 */
int page_tick(page_t *p, double now_ms)
{
    if(!p) return 0;
    int need = 0;
    bool msg  = false;

    /*
 * 阶段49：先排空本页的跨帧消息，再推本页定时器，最后递归子帧。
 * 消息队列只在页面层，JS 层不直接改另一个 realm。
 */
    for(int i = 0; i < 64 && !p->inbox.empty(); ++i)
    {
        frame_message m = std::move(p->inbox.front());
        p->inbox.erase(p->inbox.begin());
        if(p->js)
        {
            mini_ele::js_deliver_frame_message(p->js, m.json.c_str(), m.origin.c_str(), m.source_id.c_str());
            /*
 * 不能在这里 js_take_dirty：它会把脏标记清掉，稍后 rebuild_if_dirty 再取就
 * 拿不到，跨帧消息里改的 DOM 永远不会重建（阶段49 实测）。交给 rebuild 去消费。
 */
            p->dirty = 1;
            need = 1;
            msg  = true;
        }
    }

    if(p->js)
    {
        /*
 * 阶段16：按键去重标记只在"一次按键"内有意义。TEXT_INPUT 与 keydown 总在同一批事件里，
 * 到下一帧还没被消费掉就是过期的——留着会误吞掉后面的输入法字符。
 */
        p->edit_key_char = 0;
        /*
 * 阶段24 诊断：一次 tick 里的脚本执行最多给 6 秒，超了由 QuickJS 抛异常中断，
 * 免得整进程挂死只能等外部杀（WEBGLANCE_DIAG 没开时这行是空操作）。
 */
        mini_ele::js_diag_arm(6000.0);
        auto tick_t0 = std::chrono::steady_clock::now();
        bool ran = mini_ele::js_tick(p->js, now_ms) > 0;
        auto tick_t1 = std::chrono::steady_clock::now();
        /*
 * 阶段14：脚本没跑也要看画布——页面可能在别处（比如 load 之后的一次绘制、
 * 或者上一帧贴图时画布又变了）留下 canvas_pending。这时返回 1 让调用方重绘；
 * 真正要不要重建渲染树仍由 dirty 说了算（rebuild_if_dirty 里自己判断）。
 */
        if(ran || msg || p->canvas_pending)
        {
            /* 鐢诲竷鍐呭姣忓抚閮藉湪鍙橈紝鑰岃剰鍖虹煩褰㈡槸鎸夊厓绱犵洅瀛愮畻鐨勶紱鐢诲竷鐩掑瓙鎷夸笉鍒版椂
             * 灞€閮ㄩ噸缁樼殑瑁佸壀浼氭妸璐村浘瑁佹帀銆傛湁鐢诲竷寰呰创灏辩洿鎺ヨ蛋鏁村睆璺緞銆?*/
            if(p->canvas_pending) p->dirty_full = 1;
            /*
 * 阶段17 第十七片：不要再拿 p->dirty（重绘脏区）当重建前提。React/Ant 的 DOM
 * 提交发生在微任务/定时器里，`js_tick` 跑完时 p->dirty 可能还是 0，而 JS 侧
 * dirty 已经立起来了；用 p->dirty 挡一道就会把这次重建饿掉，页面停在旧渲染树，
 * 之后量到的按钮/卡片几何全是 0、点击也命中不到。多跑几轮是为了让「重建本身
 * 又触发了下一批微任务」也能落地，上限防止页面自激。
 */
            for(int i = 0; i < 4 && rebuild_if_dirty(p); i++) need = 1;
            if(p->canvas_pending) need = 1;
        }
        if(std::getenv("WEBGLANCE_FRAME_STATS"))
        {
            auto tick_t2 = std::chrono::steady_clock::now();
            std::fprintf(stderr, "[tick-split] js=%.1fms rebuild=%.1fms\n",
                         std::chrono::duration<double, std::milli>(tick_t1 - tick_t0).count(),
                         std::chrono::duration<double, std::milli>(tick_t2 - tick_t1).count());
            if(std::getenv("WEBGLANCE_JS_SPLIT"))
                mini_ele::webgl_api_stats_report(
                    std::chrono::duration<double, std::milli>(tick_t1 - tick_t0).count());
        }
        else
        {
            /*
 * 阶段50：宿主 `webglance_eval` 直接改 DOM 时 JS 侧脏标记已经立起来，
 * 但这一刻不一定有定时器在跑，`js_tick` 可能返回 0。不能让动态增删
 * iframe 等到下一次脚本活动才生效，所以这里再探一次；无脏标记时零成本。
 */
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

/*
 * 阶段7：测试用只读接口——取某个 id 元素的 textContent。
 * 只给自检用（`--selftest-js`），产品路径不依赖它。
 */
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

/*
 * 诊断用：QuickJS 分配器当前占用（--churn 里每 200 帧打一行）。
 * 产品路径不调，存在的唯一理由是"把内存增长分成 JS 堆与 C++ 侧两半"。
 */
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

/*
 * ---------------------------------------------------------------- 阶段24：Eruda DevTools
 * 形态：**惰性注入**。页面加载时不碰它，第一次按 F12（或 --devtools）才把内嵌的 eruda.js
 * 求值进页面全局，然后 init；之后再按 F12 只调 show()/hide()。
 * 为什么惰性：eruda 自身要建一棵几百节点的面板树，还要跑 MutationObserver；
 * 没人要 DevTools 的页面不该付这笔钱（打开速度、内存、以及给引擎多压一处兼容面）。
 * 已知边界（写进 ADMISSION）：eruda 依赖的 API 里 CSS.supports 一律 false、
 * screen 以视口近似、WebSocket 连接即失败——都是诚实降级，面板本身可用。
 */
static bool devtools_eval(page_t *p, const char *code, const char *name)
{
    return mini_ele::js_eval_global(p->js, code, std::strlen(code), name);
}

/*
 * 把 eruda.js 注入页面并 init。成功返回 true（此时面板已 show）。
 */
static bool devtools_inject(page_t *p)
{
    if(!p || !p->js || p->degraded) return false;
    size_t               len = 0;
    const unsigned char *src = mini_ele::eruda_js_bytes(&len);
    if(!src || len == 0)
    {
        std::fprintf(stderr, "[devtools] 鍐呭祵 eruda.js 涓虹┖锛孌evTools 涓嶅彲鐢╘n");
        return false;
    }
    if(!mini_ele::js_eval_global(p->js, reinterpret_cast<const char *>(src), len, "vendor/eruda.js"))
    {
        std::fprintf(stderr, "[devtools] eruda.js 姹傚€煎け璐ワ紝DevTools 涓嶅彲鐢╘n");
        return false;
    }
    /*
 * displaySize 显式给 80：eruda 的配置会从 localStorage['eruda-dev-tools'] 读回旧值，
 * 早期探针往里写过 displaySize:0，脏值会让面板高度算成 0（阶段24 排障踩过）。
 */
    static const char kInit[] =
        "(function(){"
        "if(typeof eruda==='undefined'||!eruda)return;"
        "try{eruda.init({defaults:{displaySize:80}});eruda.show();}catch(e){console.error('[devtools] '+e);}"
        "})();";
    if(!devtools_eval(p, kInit, "<devtools-init>"))
    {
        std::fprintf(stderr, "[devtools] eruda.init 澶辫触锛孌evTools 涓嶅彲鐢╘n");
        return false;
    }
    p->devtools_injected = 1;
    p->devtools_visible  = 1;
    /*
 * init 会一口气建树，这里先把重建跑掉，免得调用方拿到"面板还没进渲染树"的一帧。
 */
    for(int i = 0; i < 4 && rebuild_if_dirty(p); i++) { }
    page_invalidate(p);
    std::fprintf(stderr, "[devtools] eruda 宸叉敞鍏ワ紙%zu 瀛楄妭锛塡n", len);
    return true;
}

int page_devtools_toggle(page_t *p)
{
    if(!p) return 0;
    /*
 * 第一次按 F12 只负责注入：inject 内部已经 init + show 过了，
 * 这里不能再翻一次状态（否则"按 F12 打开"实际执行成 show 再 hide，面板一闪就收起来）。
 */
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
    std::fprintf(stderr, "[devtools] Eruda 闈㈡澘 %s\n", p->devtools_visible ? "鎵撳紑" : "鍏抽棴");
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

/*
 * 诊断用：不做任何 JS/事件，纯粹"建树 + render + 丢旧树"重复 N 次。
 * 用来把重建链的成本和 JS、diff、绘制彻底分开量。
 */
int page_rebuild_bench(page_t *p, int n)
{
    if(!p || !p->lex || !p->cont) return 0;
    for(int i = 0; i < n; ++i)
    {
        litehtml::document::ptr d =
            mini_ele::lexbor_build_document(p->lex, p->cont, litehtml::master_css, {}, &p->map,
                                            p->cont->base_dir);
        if(!d) return i;
        p->doc = d; /* 鏃х殑鍦ㄨ繖閲屾帀 refcount */
        p->doc->render((pixel_t) p->width);
    }
    return n;
}

/*
 * 诊断用：只建树不 render，版本同上
 */
int page_build_only_bench(page_t *p, int n)
{
    if(!p || !p->lex || !p->cont) return 0;
    for(int i = 0; i < n; ++i)
    {
        litehtml::document::ptr d =
            mini_ele::lexbor_build_document(p->lex, p->cont, litehtml::master_css, {}, &p->map,
                                            p->cont->base_dir);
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

/*
 * R18：Lexbor 解析失败回退 gumbo 后，脚本与事件都不可用。画面顶部画一条提示条，
 * 让人一眼看出"这是降级模式"，而不是把"点不动"当成事件系统的 bug。
 * 提示条画在文档之上、不参与布局与命中测试（位置固定，不随滚动移动）。
 */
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
    render_draw_text(ctx, f, "闄嶇骇妯″紡锛歀exbor 瑙ｆ瀽澶辫触锛屽凡鍥為€€ gumbo 瑙ｆ瀽鍣紝鑴氭湰涓庝簨浠朵笉鍙敤", 10, baseline,
                     0xFFFFFFFFu);
}

/* 闃舵14锛氭妸姣忎釜 canvas 鐨勫綋鍓嶄綅鍥捐创鍥為〉闈€? * 椤哄簭鏀惧湪 doc->draw 涔嬪悗銆佺紪杈戝厜鏍囦笌闄嶇骇鏉′箣鍓嶏細鐢诲竷鏄唴瀹圭殑涓€閮ㄥ垎锛? * 鍏夋爣鍜屾彁绀烘潯蹇呴』鍘嬪湪瀹冧笂闈€傚潗鏍囨槸鏂囨。鍧愭爣鍑忔粴鍔ㄥ亸绉伙紙鍜?draw_edit_caret 鍚屽彛寰勶級銆? * 浣嶅浘鎸?version 鎳掕锛坈anvas_pixels 鍐呴儴缂撳瓨锛夛紝鎵€浠ユ病鏈夊彉鍖栫殑鐢诲竷涓嶄細閲嶅 get_image_data銆?*/
static void draw_canvases(page *p, render_ctx_t *ctx, std::vector<litehtml::position> *out_boxes = nullptr)
{
    if(!p || !p->doc || !ctx || !p->lex) return;
    if(std::getenv("WEBGLANCE_NO_CANVAS_BLIT")) return;

    const int n = mini_ele::canvas_count();
    const bool dbg = std::getenv("WEBGLANCE_DEBUG_CANVAS") != nullptr;
    if(dbg) std::fprintf(stderr, "[canvas-box] count=%d\n", n);
    /* canvas 鏄暣鍧椾綅鍥撅紝涓嶈琚笂涓€娆＄粯鍒舵畫鐣欑殑瑁佸壀灞傞檺鍒讹紱鍏堝浣嶅埌鏁村潡鐢诲竷銆?*/
    render_reset_clip(ctx);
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
        if(false)
        {
            /* WebGL canvas 褰?GL 鍚堟垚灞傜敾锛堥〉闈笂璐寸殑閭ｅ紶鏄┖鐨?2D 鑳屾澘锛?             * 璐翠笂鍘荤瓑浜庣敤涓€鍧椾笉閫忔槑鐨勯粦鐩栦綇鏁村睆锛夈€傝繖閲屼粛鐒剁櫥璁板畠鐨勫睆骞曠洅锛?             * 濂借涓婂眰鎶婂帇鍦ㄧ敾甯冧笂鐨勬诞鍔ㄩ潰鏉胯ˉ鐢诲洖鏉ャ€?*/
            if(dbg) std::fprintf(stderr, "[canvas-box] %d webgl canvas, skip blit\n", i);
            if(out_boxes)
            {
                litehtml::position   gb((litehtml::pixel_t) 0, (litehtml::pixel_t) 0,
                                        (litehtml::pixel_t) 0, (litehtml::pixel_t) 0);
                litehtml::element   *gel = mini_ele::lexbor_element_for_node(p->map, cnode);
                std::shared_ptr<render_item> gri = gel ? gel->get_render_item() : nullptr;
                if(gri) gb = gri->get_placement();
                if((float) gb.width <= 0.0f || (float) gb.height <= 0.0f)
                {
                    gb.x      = 0;
                    gb.y      = 0;
                    gb.width  = (litehtml::pixel_t) e->w;
                    gb.height = (litehtml::pixel_t) e->h;
                }
                gb.y -= (litehtml::pixel_t) p->scroll_y;
                out_boxes->push_back(gb);
            }
            continue;
        }

        litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, cnode);
        if(!el)
        {
            if(dbg) std::fprintf(stderr, "[canvas-box] %d no element\n", i);
            continue;
        }
        std::shared_ptr<render_item> ri = el->get_render_item();
        if(!ri)
        {
            if(dbg) std::fprintf(stderr, "[canvas-box] %d no render item\n", i);
            continue;
        }

        /*
 * 用 get_placement()（文档坐标）而不是 pos()：litehtml 对没有内部盒子的元素
 * （canvas 退化成普通块盒）pos() 交回的是"上一个盒子的位置"，三块画布会拿到同一组
 * 坐标（实测 1,23）。get_placement() 是绝对位置，和元素几何 API 里 offsetLeft/Top 同源。
 */
        const position &box = ri->get_placement();
        int box_x = (int) box.x, box_y = (int) box.y - p->scroll_y;
        int box_w = (int) box.width, box_h = (int) box.height;
        bool zero_box = (float) box.width <= 0.0f || (float) box.height <= 0.0f;
        if(zero_box && dbg) std::fprintf(stderr, "[canvas-box] %d zero box %d,%d %dx%d\n", i,
                                         (int) box.x, (int) box.y, (int) box.width, (int) box.height);
        int                  sw = 0, sh = 0;
        const unsigned char *sp = mini_ele::canvas_pixels(e, &sw, &sh);
        if(!sp)
        {
            if(dbg) std::fprintf(stderr, "[canvas-box] %d no pixels\n", i);
            continue;
        }
        if(zero_box)
        {
            /* 甯冨眬娌＄粰 canvas 鐩掑瓙鏃讹紙litehtml 涓嶆妸 canvas 褰撴浛鎹㈠厓绱犳帓锛屽疄娴?hello-webgl
             * 杩欑被椤甸潰鎷垮埌 0x0锛夛紝娴忚鍣ㄨ涔夋槸"canvas 鏄浐鏈夊昂瀵哥殑鏇挎崲鍏冪礌"鈥斺€斿昂瀵稿氨鏄?             * width/height 灞炴€с€備箣鍓嶈繖閲屾棤鏉′欢閫€鍥炵埗瀹瑰櫒鐩掞紝浜庢槸 500脳500 鐨勭敾甯冭鍘嬫垚
             * 684脳48 鐨勪竴鏉℃í甯︼紙鏁村睆鍐呭鍙墿鏈€涓婇潰涓€鏉★級銆?             * 浣嗙埗鐩掓湁鏃舵墠绗﹀悎娴忚鍣ㄧ粨鏋滐紙aquarium 鏄?width/height:100%锛岀埗鐩?684脳528 鎵嶅锛?             * 鐢?400脳300 鐨勫睘鎬у€煎弽鑰屾妸鐢诲竷缂╁皬锛夈€傚垽鎹細鐖剁洅闈㈢Н涓嶅埌灞炴€ч潰绉叚鎴愭椂鎵嶇畻
             * "瑁呬笉涓?锛屾敼鐢ㄥ浐鏈夊昂瀵革紱鍚﹀垯浠嶆寜鐖剁洅璐淬€傚睘鎬т笉鏄函鏁板瓧锛坵idth:100%锛夋椂鍚岀悊鎸夌埗鐩掋€?*/
            int  aw = 0, ah = 0;
            bool attr_size = false;
            {
                std::string ws = frame_attr(cnode, "width");
                std::string hs = frame_attr(cnode, "height");
                if(!ws.empty() && !hs.empty() && ws.find('%') == std::string::npos &&
                   hs.find('%') == std::string::npos)
                {
                    aw = std::atoi(ws.c_str());
                    ah = std::atoi(hs.c_str());
                    attr_size = (aw > 0 && ah > 0);
                }
            }
            int px = 0, py = 0, pw = 0, phh = 0;
            if(litehtml::element *par = el->parent().get())
            {
                if(std::shared_ptr<render_item> pri = par->get_render_item())
                {
                    const position &pb = pri->get_placement();
                    if((int) pb.width > 0 && (int) pb.height > 0)
                    {
                        px  = (int) pb.x;
                        py  = (int) pb.y - p->scroll_y;
                        pw  = (int) pb.width;
                        phh = (int) pb.height;
                    }
                }
            }
            bool use_attr = false;
            /* If the canvas declares CSS width/height (typically style="width:100%;height:100%"),
             * the browser scales the drawing buffer into the CSS box instead of blitting it 1:1
             * at attribute size. fishtank's 1024x1024 canvas was being laid out at attribute size,
             * so only the top-left 700x560 slice was visible (sand fell outside the viewport). */
            bool css_sized = !el->css().get_width().is_predefined() ||
                             !el->css().get_height().is_predefined();
            if(attr_size && css_sized && pw > 0 && phh > 0)
            {
                box_w = pw;
                box_h = phh;
            }
            else if(attr_size)
            {
                if(pw <= 0 || phh <= 0) use_attr = true;
                else if((long long) pw * phh * 10 < (long long) aw * ah * 6) use_attr = true;
            }
            if(use_attr)
            {
                box_w = aw;
                box_h = ah;
            }
            else if(pw > 0 && phh > 0)
            {
                box_x = px;
                box_y = py;
                box_w = pw;
                box_h = phh;
            }
            else
            {
                box_x = 0;
                box_y = -p->scroll_y;
                box_w = sw;
                box_h = sh;
            }
        }
        if(dbg) std::fprintf(stderr, "[canvas-box] %d blit %d,%d %dx%d src %dx%d op=%.2f\n", i, box_x,
                             box_y, box_w, box_h, sw, sh, (double) el->css().get_effective_opacity());

        if(dbg)
        {
            const unsigned char *mid = sp + ((size_t) (sh / 2) * sw + sw / 2) * 4;
            std::fprintf(stderr, "[canvas-box] %d src mid=%d,%d,%d,%d\n", i, (int) mid[0], (int) mid[1],
                         (int) mid[2], (int) mid[3]);
            /* sample a few extra spots: lower-left quadrant shows up as a black hole on some pages */
            const size_t probes[4][2] = {
                {(size_t) sw / 4, (size_t) sh * 3 / 4},
                {(size_t) sw * 3 / 4, (size_t) sh / 4},
                {(size_t) sw / 4, (size_t) sh / 4},
                {(size_t) sw * 3 / 4, (size_t) sh * 3 / 4}};
            for(int pi = 0; pi < 4; ++pi)
            {
                size_t at = (probes[pi][1] * (size_t) sw + probes[pi][0]) * 4;
                if(at + 3 >= (size_t) sw * (size_t) sh * 4) continue;
                std::fprintf(stderr, "[canvas-box] %d probe@%zu,%zu=%d,%d,%d,%d\n", i, probes[pi][0],
                             probes[pi][1], (int) sp[at], (int) sp[at + 1], (int) sp[at + 2],
                             (int) sp[at + 3]);
            }
        }

        render_blit_rgba(ctx, sp, sw, sh, box_x, box_y, box_w, box_h,
                         el->css().get_effective_opacity());
        if(dbg)
        {
            unsigned char q[4] = {0, 0, 0, 0};
            render_debug_get_px(ctx, box_x + box_w / 2, box_y + box_h / 2, q);
            std::fprintf(stderr, "[canvas-box] %d after blit px=%d,%d,%d,%d\n", i, (int) q[0],
                         (int) q[1], (int) q[2], (int) q[3]);
        }
        if(out_boxes)
        {
            litehtml::position vb;
            vb.x      = (litehtml::pixel_t) box_x;
            vb.y      = (litehtml::pixel_t) box_y;
            vb.width  = (litehtml::pixel_t) box_w;
            vb.height = (litehtml::pixel_t) box_h;
            out_boxes->push_back(vb);
        }
    }
}

/* litehtml 瀵逛竴閮ㄥ垎缁濆瀹氫綅瀹瑰櫒锛堝吀鍨嬩緥瀛愶細鐖剁骇鍐欐垚 display:table 鐨勯偅绫婚〉闈級
 * 鏍规湰涓嶇粰鐩掞細render item 鐨?placement 涓€鐩?0x0锛屼簬鏄鍣ㄧ殑 background / border-radius
 * 姘歌繙涓嶄細琚敾锛屽鍣ㄤ篃娌℃硶鍏呭綋鈥滈噸缁樿鍓尯鈥濄€傝繖閲岀敤瀹冪殑瀛愭爲鐩掑苟闆嗚ˉ鍑哄鍣ㄧ洅锛? * 鍙ˉ鍑犱綍銆佷笉鏀归〉闈㈢殑鏍峰紡璇箟銆?*/
static void panel_union_box(litehtml::element *el, litehtml::position &acc, bool &has, int depth)
{
    if(!el || depth > 4) return;
    for(const auto &child : el->children())
    {
        litehtml::element *ce = child.get();
        if(!ce || ce->css().get_display() == litehtml::display_none) continue;
        std::shared_ptr<litehtml::render_item> ri = ce->get_render_item();
        if(ri)
        {
            litehtml::position b = ri->get_placement();
            if(b.width > (litehtml::pixel_t) 0 && b.height > (litehtml::pixel_t) 0)
            {
                if(!has) { acc = b; has = true; }
                else
                {
                    litehtml::pixel_t x0 = std::min(acc.x, b.x);
                    litehtml::pixel_t y0 = std::min(acc.y, b.y);
                    litehtml::pixel_t x1 = std::max(acc.x + acc.width, b.x + b.width);
                    litehtml::pixel_t y1 = std::max(acc.y + acc.height, b.y + b.height);
                    acc.x      = x0;
                    acc.y      = y0;
                    acc.width  = x1 - x0;
                    acc.height = y1 - y0;
                }
            }
        }
        panel_union_box(ce, acc, has, depth + 1);
    }
}

/* canvas 浣嶅浘鏄湪 doc->draw 涔嬪悗鏁村潡璐翠笂鍘荤殑锛屼簬鏄彔鍦ㄧ敾甯冧笂鏂圭殑娴姩闈㈡澘
 * 锛堥〉闈㈠父瑙佺殑鈥滃彸涓婅鎺у埗闈㈡澘 / 宸︿笂瑙掔姸鎬佹潯鈥濓級浼氳鏁村潡鐩栨帀銆? * 杩欓噷鎶婁笌鐢诲竷鐩镐氦鐨勫畾浣嶅厓绱狅紙absolute/fixed 鎴栧甫 z-index锛夋寜鏂囨。椤哄簭鍐嶇敾涓€閬嶏紝
 * 浠嶇劧浜ょ粰 litehtml 鑷繁鐢伙紝鍙妸瑁佸壀缂╁埌杩欎簺鐩掑瓙鍐咃紝闈㈡澘鐨勫簳鑹层€佹枃瀛椼€佸渾瑙掗兘鍥炴潵浜嗐€?*/
static void redraw_canvas_overlays(page *p, render_ctx_t *ctx,
                                   const std::vector<litehtml::position> &canvas_boxes)
{
    if(!p || !p->doc || !ctx || canvas_boxes.empty()) return;
    if(std::getenv("WEBGLANCE_NO_OVERLAY")) return;
    std::vector<litehtml::position> picked;
    for(const auto &kv : p->map)
    {
        litehtml::element *el = kv.first;
        if(!el) continue;
        litehtml::element_position epos = el->css().get_position();
        int z = el->css().get_z_index();
        if(std::getenv("WEBGLANCE_DEBUG_PANEL") && std::strcmp(el->get_attr("id", ""), "uiContainer") == 0)
        {
            static int s_disp = -1, s_bw = -1;
            std::shared_ptr<litehtml::render_item> ri0 = el->get_render_item();
            litehtml::position b0 = ri0 ? ri0->get_placement() : litehtml::position();
            int disp0 = (int) el->css().get_display();
            if(disp0 != s_disp || (int) b0.width != s_bw)
            {
                s_disp = disp0;
                s_bw = (int) b0.width;
                litehtml::position p0 = ri0 ? ri0->pos() : litehtml::position();
                std::fprintf(stderr, "[uic0] pos=%d z=%d box=%.0f,%.0f %.0fx%.0f cbox=%.0f,%.0f %.0fx%.0f\n",
                             (int) epos, z, (double) b0.x, (double) b0.y, (double) b0.width,
                             (double) b0.height, (double) p0.x, (double) p0.y, (double) p0.width,
                             (double) p0.height);
                litehtml::element *par = el->parent().get();
                litehtml::position pb;
                if(par && par->get_render_item()) pb = par->get_render_item()->get_placement();
                std::fprintf(stderr, "[uic1] parent=%s cls=%s pbox=%.0f,%.0f %.0fx%.0f ppos=%d pdisp=%d "
                                     "css_w=%d css_right=%d css_top=%d disp=%d\n",
                             par ? par->get_attr("id", "") : "(null)",
                             par ? par->get_attr("class", "") : "",
                             (double) pb.x, (double) pb.y, (double) pb.width, (double) pb.height,
                             par ? (int) par->css().get_position() : -1,
                             par ? (int) par->css().get_display() : -1,
                             (int) el->css().get_width().is_predefined(),
                             (int) el->css().get_offsets().right.is_predefined(),
                             (int) el->css().get_offsets().top.is_predefined(),
                             (int) el->css().get_display());
            }
        }
        if(epos != litehtml::element_position_absolute &&
           epos != litehtml::element_position_fixed && z <= 0)
            continue;
        std::shared_ptr<litehtml::render_item> ri = el->get_render_item();
        if(!ri) continue;
        litehtml::position box = ri->get_placement();
        box.y -= (litehtml::pixel_t) p->scroll_y;
        if(std::getenv("WEBGLANCE_DEBUG_PANEL") && std::strcmp(el->get_attr("id", ""), "uiContainer") == 0)
        {
            static int s_uic = 0;
            if(s_uic++ < 12)
                std::fprintf(stderr, "[uic] pos=%d z=%d box=%.0f,%.0f %.0fx%.0f pad=%.0f,%.0f\n",
                             (int) epos, z, (double) box.x, (double) box.y, (double) box.width,
                             (double) box.height, (double) ri->get_paddings().left,
                             (double) ri->get_paddings().top);
        }
        if(box.width <= (litehtml::pixel_t) 0 || box.height <= (litehtml::pixel_t) 0) continue;
        bool overlap = false;
        for(const auto &cb : canvas_boxes)
        {
            if(box.x >= cb.x + cb.width || box.x + box.width <= cb.x ||
               box.y >= cb.y + cb.height || box.y + box.height <= cb.y)
                continue;
            overlap = true;
            break;
        }
        if(!overlap) continue;
        bool contained = false;
        for(const auto &q : picked)
            if(box.x >= q.x && box.y >= q.y && box.x + box.width <= q.x + q.width &&
               box.y + box.height <= q.y + q.height)
            {
                contained = true;
                break;
            }
        if(std::getenv("WEBGLANCE_DEBUG_PANEL"))
        {
            static int s_p = 0;
            if(s_p++ < 24)
                std::fprintf(stderr, "[panel] el=%p pos=%d z=%d box=%.0f,%.0f %.0fx%.0f id=%s cls=%s\n",
                             (void *) el, (int) epos, z, (double) box.x, (double) box.y,
                             (double) box.width, (double) box.height,
                             el->get_attr("id", ""), el->get_attr("class", ""));
        }
        if(!contained) picked.push_back(box);
    }
    for(auto &r : picked)
    {
        if(std::getenv("WEBGLANCE_DEBUG_OVERLAY"))
            std::fprintf(stderr, "[overlay] rect=%d,%d %dx%d canvas=%d,%d %dx%d\n",
                         (int) r.x, (int) r.y, (int) r.width, (int) r.height,
                         (int) canvas_boxes[0].x, (int) canvas_boxes[0].y,
                         (int) canvas_boxes[0].width, (int) canvas_boxes[0].height);
        /* litehtml 鐨?doc->draw 鍙敤 rect 鍓旈櫎鍏冪礌銆佷笉璁剧疆缁樺埗瑁佸壀锛屾墍浠ヨ繖閲屽繀椤昏嚜宸?         * 鎶婅鍓缉鍒伴潰鏉跨洅瀛愬唴锛屽惁鍒欓噸缁樹細鍦ㄦ暣鍧楃敾甯冧笂鎶婇〉闈㈣儗鏅啀鍒蜂竴閬嶏紙鐢婚潰鍏ㄩ粦锛夈€?*/
        render_push_clip(ctx, (int) r.x, (int) r.y, (int) r.width, (int) r.height);
        p->doc->draw((uint_ptr) ctx, 0, 0, &r);
        render_pop_clip(ctx);
    }
}
/*
 * 阶段17 第二十六片：内联 SVG 图标。
 * litehtml 不画 `<svg>`，Element Plus / pure-admin 的菜单、弹窗关闭、下拉箭头都是
 * 内联 path。这里把 DOM 子树重新序列化成一段独立 SVG，交给 nanosvg 光栅化，再按
 * 元素自己的 placement 贴回画布。只承诺图标子集：path 填充 / viewBox / transform /
 * currentColor；渐变、clipPath、mask、SVG 文本不在承诺内。
 */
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
        return; /* 图标不含有意义的文本节点，跳过免转义开销 */
    }
    if(node->type != LXB_DOM_NODE_TYPE_ELEMENT) return;

    lxb_dom_element_t *element = lxb_dom_interface_element(node);
    size_t             name_len = 0;
    const unsigned char        *name     = lxb_dom_element_local_name(element, &name_len);
    if(!name || name_len == 0) return;
    std::string tag((const char *) name, name_len);
    if(tag == "script" || tag == "style" || tag == "defs" || tag == "symbol" || tag == "clipPath" || tag == "mask")
        return;

    /*
 * `<use href="#id">`：按 DOM 里的 id 找目标，展开目标子树。图标精灵常见这种写法。
 */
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

        /*
 * 两类不是"页面图标"的 SVG：
 *  - iconify 的 sprite 容器：直接挂在 body 上、0,0、不可见；
 *  - `<img>` 里的 fallback SVG：图片本身由宿主绘制，里面的 svg 不能再按图标贴一次。
 */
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

        /*
 * 菜单项是 `el-icon + span` 的 flex 行；上游 flex 布局把图标排到了文字右边
 * （实测 x≈100，而文字从 pos.x+40 起）。兼容绘制已经按"左图标 + 右文字"
 * 定了口径，这里把图标统一放回左侧 12px 的图标槽，16px 居中。
 */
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

        /*
 * currentColor 取元素自己的 color；图标一般继承父级。
 */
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
        std::fprintf(stderr, "[svg] 鍥炬爣 %d 涓凡缁樺埗锛?d 涓厜鏍呭寲澶辫触\n", drawn, failed);
}

/*
 * Element Plus 的 `.el-menu-item` 是 `<a><li>` 结构里的块：litehtml 会给它建出
 * render_item，但 `document::draw` 走不到这一支（菜单项整块不进绘制，背景色测试
 * 也证明不是被父级盖住）。这里按**明确支持的子集**兜底：只对带 `el-menu-item`
 * 类的元素补一次背景 + 文本，几何仍取 litehtml 自己算出的 placement，不动第三方源码。
 */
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
        /*
 * 选中态也必须走 CSS 计算值：以前这里硬编码 #ecf5ff/#409eff，深色主题下
 * 会把首项画成浅蓝底，和侧栏对不上。CSS 变量现在能动态解析，就不再兜底色。
 */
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

/*
 * 根级 filter 的明确子集：grayscale() / invert()。
 * pure-admin 的“灰色模式/色弱模式”只给 <html> 加 filter，litehtml 不处理，
 * 这里在页面内容画完后按 0xAABBGGRR 像素做一次后处理；原生横幅不参与。
 */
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

    /*
 * 深的孩子先处理，父容器后处理——嵌套 filter 才能按 CSS 组合生效。
 */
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

/*
 * 阶段61：position:sticky 的顶部子集。
 * litehtml 现在能识别 sticky，但它只把元素留在文档流里，不知道页面滚动。
 * 每次绘制前按“文档 y - scroll_y”算它是否已经顶到视口上沿，把差值写进
 * render_item；litehtml 在 draw_positioned 分支给整棵子树统一加这个偏移。
 * 只支持 top:0（或 top:Npx）；左右 / bottom / 嵌套滚动容器暂不处理。
 */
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

/* 椤甸潰鍖哄煙鍦ㄧ獥鍙ｉ噷鐨勯《杈癸細椤舵爮锛坆ar锛夊崰鎺夌殑閭ｅ嚑琛屼笉灞炰簬椤甸潰銆? * 鑿滃崟闈㈡澘灞曞紑鏃?main 浼氭妸 inset 璁炬垚鏁村睆锛岄偅鍙槸"鍒惉鍍忕礌"鐨勪俊鍙凤紝
 * 椤甸潰鏈韩浠嶈鐢伙紝鎵€浠ヨ秴杩囧崐灞忕殑 inset 涓€寰嬪綋 0 澶勭悊銆?*/
static int page_layout_inset(const page_t *p, int height)
{
    int inset = p ? p->top_inset : 0;
    if(inset < 0) inset = 0;
    if(inset > height / 2) inset = 0;
    if(inset >= height) inset = 0;
    return inset;
}

int page_render(page_t *p, uint32_t *pixels, int width, int height, int stride_px)
{
    if(!p || !p->doc || !pixels) return -1;

    /* ctx 鐨?(0,0) 灏辨槸椤甸潰宸︿笂瑙掞細鎶婄紦鍐插尯鎸囬拡涓嬬Щ inset 琛屻€侀珮搴﹀噺 inset锛?     * 椤甸潰鍐呭锛堝惈 canvas / 娴姩闈㈡澘 / iframe / 鍏夋爣锛夊叏閮ㄨ嚜鍔ㄨ惤鍒伴《鏍忎笅闈紝
     * 椤舵爮閭ｅ嚑琛岀暀缁欏澹冲幓鐢汇€?*/
    int inset = page_layout_inset(p, height);
    int ctx_h = height - inset;
    if(ctx_h < 1) ctx_h = 1;
    render_ctx_t *ctx = render_create(pixels + (size_t) inset * (size_t) stride_px, width, ctx_h, stride_px);
    if(!ctx)
    {
        std::fprintf(stderr, "[page] 娓叉煋涓婁笅鏂囧垱寤哄け璐n");
        return -1;
    }

    p->cont->ctx = ctx;
    render_clear(ctx, p->background);
    if(std::getenv("WEBGLANCE_PROBE_PIX"))
    {
        static int n1 = 0;
        if(n1++ < 2) std::fprintf(stderr, "[probe-pix] render %dx%d stride=%d\n", width, height, stride_px);
        for(int y = 0; y < 60 && y < height; ++y)
            for(int x = 0; x < 120 && x < width; ++x) pixels[(size_t) y * (size_t) stride_px + x] = 0xFFFF00FFu;
    }

    /* clip 鏄?*鏂囨。鍧愭爣**锛歭itehtml 鐢ㄥ畠鍓旈櫎鐢讳笉鍒扮殑鍏冪礌銆傛粴鍔ㄥ悗鍙绐楀彛鍦ㄦ枃妗ｉ噷
     * 灏辨槸 [scroll_y, scroll_y+height)锛屼紶 (0,0) 浼氭妸涓嬮潰鏁寸墖鍐呭鍓旀帀銆?*/
    position clip((pixel_t) 0, (pixel_t) p->scroll_y, (pixel_t) width, (pixel_t) ctx_h);
    sticky_apply(p);
    p->doc->draw((uint_ptr) ctx, 0, 0, &clip);

    compat_draw_menu_items(p, ctx, clip);
    compat_draw_svg_icons(p, ctx, clip);

    std::vector<litehtml::position> canvas_boxes;
    draw_canvases(p, ctx, &canvas_boxes);
    redraw_canvas_overlays(p, ctx, canvas_boxes);
    draw_edit_caret(p, ctx);
    compat_apply_element_filters(p, pixels, width, height, stride_px);
    /*
 * 阶段49：子页画在父页内容之上；父页的 filter 不应作用到 iframe 内部。
 */
    draw_frames(p, pixels, width, height, stride_px, 0, 0, width, height);
    draw_degraded_banner(p, ctx, width);

    p->cont->ctx = nullptr;
    render_destroy(ctx);

    /*
 * 整屏都画过了，脏区清空
 */
    p->canvas_pending = 0;
    p->dirty      = 0;
    p->dirty_full = 0;
    p->dirty_rect_count = 0;
    p->dirty_scroll     = 0;
    p->last_scroll_y    = p->scroll_y; /* 阶段15 第二片：给下一帧的 blit 对账 */
    p->last_w           = width;
    p->last_h           = height;
    p->dirty_why  = NULL;
    return 0;
}

void page_invalidate(page_t *p)
{
    dirty_all(p, "鏆撮湶/閲嶆帓璇锋眰");
}

void page_invalidate_rect(page_t *p, int x, int y, int w, int h)
{
    dirty_union_view(p, x, y, x + w, y + h);
}

int page_render_dirty(page_t *p, uint32_t *pixels, int width, int height, int stride_px)
{
    auto prof_t0 = std::chrono::steady_clock::now();
    if(!p || !p->doc || !pixels) return -1;
    if(!p->dirty) return 1; /* 娌℃湁鑴忓尯锛氱紦鍐插尯鍐呭浠嶇劧鏈夋晥锛岃皟鐢ㄦ柟鐩存帴 present 灏辫 */
    if(std::getenv("WEBGLANCE_PROBE_PIX"))
    {
        /* 璇婃柇锛氱洿鎺ユ敼鍍忕礌缂撳啿锛岀‘璁?杩欏潡缂撳啿鏄笉鏄獥鍙ｇ湡姝ｆ樉绀虹殑閭ｅ潡" */
        static int n2 = 0;
        if(n2++ < 2) std::fprintf(stderr, "[probe-pix] dirty %dx%d stride=%d\n", width, height, stride_px);
        for(int y = 0; y < 60 && y < height; ++y)
            for(int x = 0; x < 120 && x < width; ++x) pixels[(size_t) y * (size_t) stride_px + x] = 0xFFFF00FFu;
    }

    /*
 * --- 阶段15 第二片：滚动搬像素（blit-scroll）---
 * 整页滚动是唯一一种"旧画面几乎全有用"的脏屏：内容只是整体平移了 dy。
 * 所以先把缓冲区里的页面像素按 dy 搬一次，再把露出来的那条重画。
 * 只在**每一项都能核对**时才搬，否则退回整屏：
 *   - 脏区纯粹来自滚动（dirty_scroll），没有混进 DOM 重建 / canvas 像素；
 *   - 还是同一块缓冲、同一个视口（上次渲染的 w/h 与本次一致）；
 *   - 上次真的画过（last_scroll_y != -1），位移没超过可见高。
 */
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
            /*
 * 内容上移：第 y 行 ← 原来的第 y+dy 行；露出的是底部 blit_dy 行
 */
            std::memmove(pixels + (size_t) page_top * stride_px,
                         pixels + (size_t) (page_top + blit_dy) * stride_px,
                         (size_t) rows * pitch);
            p->dirty_rects[0].x0 = 0;
            p->dirty_rects[0].y0 = height - blit_dy;
        } else
        {
            /*
 * 内容下移：第 y 行 ← 原来的第 y+dy 行（dy 负数，源在上面）；露出的是顶部 blit_dy 行
 */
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
            std::fprintf(stderr, "[page] 鎼?%d px + 琛ユ潯 %d px锛坆lit-scroll #%d锛塡n", blit_dy,
                         (blit_dy > 0 ? blit_dy : -blit_dy), p->blit_count);
    }

    /* 鍜?page_render 鍚屼竴鍙ｅ緞锛歝tx 鐨?(0,0) = 椤甸潰宸︿笂瑙掞紙椤舵爮涓嬮潰绗?1 琛岋級 */
    int inset = page_layout_inset(p, height);
    int ctx_h = height - inset;
    if(ctx_h < 1) ctx_h = 1;
    render_ctx_t *ctx = render_create(pixels + (size_t) inset * (size_t) stride_px, width, ctx_h, stride_px);
    if(!ctx)
    {
        std::fprintf(stderr, "[page] 娓叉煋涓婁笅鏂囧垱寤哄け璐n");
        return -1;
    }

    p->cont->ctx = ctx;

    double blit_ms = 0.0;
    if(p->dirty_full || p->degraded)
    {
        /*
 * 整屏路径：和 page_render 完全一致（降级提示条要横跨整屏，也走这里）
 */
        render_clear(ctx, p->background);
        position clip((pixel_t) 0, (pixel_t) p->scroll_y, (pixel_t) width, (pixel_t) ctx_h);
        p->doc->draw((uint_ptr) ctx, 0, 0, &clip);
        compat_draw_menu_items(p, ctx, clip);
    compat_draw_svg_icons(p, ctx, clip);
        std::vector<litehtml::position> canvas_boxes;
        {
            auto bt0 = std::chrono::steady_clock::now();
            draw_canvases(p, ctx, &canvas_boxes);
            blit_ms += std::chrono::duration<double, std::milli>(
                           std::chrono::steady_clock::now() - bt0).count();
        }
        redraw_canvas_overlays(p, ctx, canvas_boxes);
        draw_frames(p, pixels, width, height, stride_px, 0, 0, width, height);
        draw_edit_caret(p, ctx);
        std::fprintf(stderr, "[page] 閲嶇粯 %dx%d锛堟暣灞忥紝鍘熷洜锛?s锛塡n", width, height,
                     p->dirty_why ? p->dirty_why : (p->degraded ? "闄嶇骇" : "棣栧抚"));
    } else if(p->dirty_rect_count <= 0)
    {
        /*
 * 极端情况：dirty 立起来了但矩形一个没记住（矩形全在视口外被丢弃）。
 * 此时缓冲区其实仍然有效，按"没有脏区"处理，别白画一遍。
 */
        p->dirty = 0;
        p->dirty_full = 0;
        return 1;
    } else
    {
        /*
 * 阶段15 第二片：逐个矩形重画。两层 clip 缺一不可：
 * ① ctx 的裁剪栈（视口坐标）保证不会有元素画到脏区外面；
 * ② 传给 document::draw 的 clip（文档坐标）让 litehtml 自己跳过不在脏区里的盒子，
 *    这样局部重绘才真的省下工作量，而不是"画全屏再裁一遍"。
 */
        long long area = 0;
        for(int i = 0; i < p->dirty_rect_count; i++)
        {
            int dx = p->dirty_rects[i].x0;
            int dy = p->dirty_rects[i].y0;
            int dw = p->dirty_rects[i].x1 - dx;
            int dh = p->dirty_rects[i].y1 - dy;
            if(dw <= 0 || dh <= 0) continue;
            /* 鑴忓尯鏄墿鐞嗭紙绐楀彛锛夊潗鏍囷紝ctx / clip 鏄〉闈㈠潗鏍囷細鏁村潡涓婄Щ inset 琛?*/
            int py0 = dy - inset;
            int py1 = dy + dh - inset;
            if(py1 <= 0) continue;
            if(py0 < 0) py0 = 0;
            dh = py1 - py0;
            if(dh <= 0) continue;
            area += (long long) dw * dh;

            render_push_clip(ctx, dx, py0, dw, dh);
            render_fill_rect(ctx, dx, py0, dw, dh, p->background);
            position clip((pixel_t) dx, (pixel_t) (py0 + p->scroll_y), (pixel_t) dw, (pixel_t) dh);
            p->doc->draw((uint_ptr) ctx, 0, 0, &clip);
            std::vector<litehtml::position> canvas_boxes;
            draw_canvases(p, ctx, &canvas_boxes);
            redraw_canvas_overlays(p, ctx, canvas_boxes);
            draw_frames(p, pixels, width, height, stride_px, dx, dy, dx + dw, dy + dh);
            draw_edit_caret(p, ctx);
            render_pop_clip(ctx);
        }

        /*
 * 日志同样收敛：定时器页面每秒 4 次局部重绘，逐条打就是刷屏（阶段7 的 1839 行就是这么来的）
 */
        ++p->repaint_count;
        if(p->repaint_count <= 3 || (p->repaint_count % 64) == 0)
        {
            if(p->dirty_rect_count == 1)
                std::fprintf(stderr, "[page] 閲嶇粯 #%d %d,%d %dx%d锛堣剰鍖猴級\n", p->repaint_count,
                             p->dirty_rects[0].x0, p->dirty_rects[0].y0,
                             p->dirty_rects[0].x1 - p->dirty_rects[0].x0,
                             p->dirty_rects[0].y1 - p->dirty_rects[0].y0);
            else
                std::fprintf(stderr, "[page] 閲嶇粯 #%d %d 鍧?%lld px锛堝鐭╁舰鑴忓尯锛塡n", p->repaint_count,
                             p->dirty_rect_count, area);
        }
    }

    draw_degraded_banner(p, ctx, width);

    if(std::getenv("WEBGLANCE_PROBE_PIX_END"))
    {
        /* 璇婃柇锛氬湪鏈€鍚庝竴姝ョ洿鎺ユ敼鍍忕礌缂撳啿鈥斺€斿嚭鐜版磱绾㈣鏄?鍓嶉潰鐢荤殑涓滆タ琚悗闈㈢洊鎺変簡"锛?         * 涓嶅嚭鐜拌鏄庤繖鍧楃紦鍐蹭笉鏄渶缁堟樉绀虹殑銆?*/
        for(int y = 0; y < 80 && y < height; ++y)
            for(int x = 0; x < 160 && x < width; ++x) pixels[(size_t) y * (size_t) stride_px + x] = 0xFFFF00FFu;
    }

    p->cont->ctx = nullptr;
    render_destroy(ctx);

    p->dirty      = 0;
    p->dirty_full = 0;
    p->dirty_rect_count = 0;
    p->dirty_scroll     = 0;
    p->last_scroll_y    = p->scroll_y; /* 阶段15 第二片：给下一帧的 blit 对账 */
    p->last_w           = width;
    p->last_h           = height;
    p->dirty_why  = NULL;
    p->canvas_pending = 0;
    if(std::getenv("WEBGLANCE_FRAME_STATS"))
    {
        auto prof_t1 = std::chrono::steady_clock::now();
        std::fprintf(stderr, "[page-repaint] %dx%d %.1fms (canvas_blit=%.1fms)\n", width, height,
                     std::chrono::duration<double, std::milli>(prof_t1 - prof_t0).count(), blit_ms);
    }
    return 0;
}

int page_drop_file(page_t *p, const char *path, int x, int y)
{
    if(!p || !p->js || !path || !path[0]) return 0;

    /*
 * 走一次真实的 hover 命中，坐标口径和鼠标点击完全一致；
 * 落点没有元素时再按点找一次，避免 over_node 还停在上一帧。
 */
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
    if(top_inset == p->top_inset) return;
    p->top_inset = top_inset;
    /* 椤舵爮楂樺害鍙樹簡 = 椤甸潰瑙嗗彛楂樺害鍙樹簡锛屽繀椤婚噸鎺掞紙`height:100%` 鐨勫鍣ㄨ璺熺潃缂╋級銆?     * 鍙湁鐪熺殑鎹簡楂樺害鎵嶉噸鎺掞紝main 姣忓抚閮借皟杩欎釜 setter銆?*/
    if(p->doc && p->width > 0 && p->height > 0) page_set_viewport(p, p->width, p->height);
    dirty_all(p, "椤舵爮楂樺害鍙樺寲");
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

/*
 * 阶段6：文档标题（窗口标题用）。没有 `<title>` 返回空串，由调用方决定兜底文案
 */
const char *page_title(page_t *p)
{
    return p ? p->title : "";
}

/*
 * 阶段17 第四十片：给 img.naturalWidth / naturalHeight / complete 查原始尺寸。
 */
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

} /* extern "C" */


